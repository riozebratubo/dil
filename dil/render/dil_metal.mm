// DIL - the Metal backend. See dil_gpu.h.
//
// dil_vulkan.cpp's renderer, drawn the Metal way: the same draw list, the same layers with their per-size pool and
// their frame-to-frame cache, the same effects (blur on a halved copy or smaller, shadow, the variants) and
// ShaderEffects. The shaders are MSL source that dilc wrote when DIL was built (dilc --msl-builtins for the built-ins,
// --msl-embed for a screen's own), compiled here with newLibraryWithSource (Q4): no .metallib, no Metal toolchain to
// build an app, and the OS caches what it compiled.
//
// One MTLDevice and one queue for every window: the host points set_native_window() at the main window's
// CAMetalLayer or a child's (a Window element, a popup) before each frame_begin(), and textures, pipelines and layer
// targets are shared between them. A machine with no Metal device (a virtual machine) fails init() and the host stays
// on GL.
//
// Buffering: up to kSlots command buffers in flight. Each frame (and each render_to_rgba) takes the next slot, whose
// vertex and index buffers it writes after waiting for the command buffer that last used them. Uniforms and the
// effect quads go in with set*Bytes. Textures are private to the GPU: pixels reach them by a blit from a staging
// buffer, recorded in an upload command buffer that is committed just before the next frame's, so the queue's order
// is the order DIL asked for and nothing on the CPU waits. Metal's own hazard tracking orders the passes that write a
// layer's texture before the ones that read it, which is what Vulkan's one-frame-in-flight bought.
//
// Coordinates: every pass is drawn with the item's top in row 0 of its target. Metal's clip y points up and a
// texture's row 0 is the top (y = +1), so every projection here is GL's unflipped one, `ortho(..., flip_y = false)`,
// the screen's and the layers' alike, and a texture is sampled with v = 0 at its top row, which is how pictures are
// uploaded and how the layers are drawn. Read-backs come out top row first with no flipping.
//
// Two ways to a frame. Windowed: frame_begin() takes the layer's next drawable, render() draws into it, frame_end()
// presents. Headless: render_to_rgba() draws into a texture of its own and reads it back, which is what the tests
// compare with GL (dil_test_grab.cpp, DIL_TEST_RENDERER=metal) -- it needs only the device, no layer.

#include "dil/render/dil_gpu.h"

#ifdef DIL_HAVE_METAL

#include "dil/runtime/dil_log.h"

#include "dil_msl_builtins.h"

#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#import <QuartzCore/CAMetalLayer.h>

#include <math.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

#include <algorithm>
#include <atomic>
#include <string>
#include <utility>
#include <vector>

#if !__has_feature(objc_arc)
#error "dil_metal.mm is built with ARC (-fobjc-arc)"
#endif

namespace dil {
namespace gpu {
namespace metal {

namespace {

namespace ms = ::dil::gpu::msl;

constexpr int        kSlots       = 3;        // command buffers in flight
constexpr int        kMaxTarget   = 4096;     // a layer's texture, as the other backends cap it
constexpr int        kMaxTexture  = 16384;    // every Mac GPU Metal runs on
constexpr MTLPixelFormat kColor   = MTLPixelFormatBGRA8Unorm;   // the drawables', the layers', render_to_rgba's
constexpr size_t     kFragBytes   = ms::kFragUniformSize;       // 112; a ShaderEffect's block is its first 80
constexpr size_t     kVertBytes   = ms::kVertUniformSize;       // 64

// 48 bytes of the built-ins' own and a shader variant's uP0..uP3.
static_assert(kFragBytes == 112, "the fragment uniform block is std140's 112 bytes");
static_assert(sizeof(DrawVert) == 20, "DrawVert is pos, uv, col");
static_assert(sizeof(DrawIdx) == 4, "indices are 32-bit");

void complain(const char* what, const char* detail) { ::dil::log_error("dil", "metal: %s: %s", what, detail); }

void complain_ns(const char* what, NSError* err)
{
    complain(what, err ? [[err localizedDescription] UTF8String] : "(no detail)");
}

//-----------------------------------------------------------------------------
// State
//-----------------------------------------------------------------------------

// A texture DIL samples: a picture, the font atlas, or a layer's pixels.
struct Tex
{
    id<MTLTexture> tex = nil;
    int            w = 0, h = 0;
    bool           r8_as_rgba = false;   // an R8 texture stored as RGBA8 (no texture swizzle on this GPU)
    bool           used = false;
};

struct Target
{
    Tex  t;
    // A stencil, made the first time a pass drawn into it asks for one
    // (DrawPass::stencil: stencil-then-cover fills), and kept with it.
    id<MTLTexture> stencil = nil;
    bool mips = false;   // layer.mipmap's copy, with a mip chain
    bool busy = false;
    bool held = false;
    int  idle = 0;
};

// What is kept of a layer between frames, matched by what drew it
// (dil_draw.h's match_layers(), P11).
using CachedLayer = CachedLayerSlot;

struct Pipe
{
    id<MTLFunction>             frag      = nil;
    id<MTLRenderPipelineState>  blend_on  = nil;
    id<MTLRenderPipelineState>  blend_off = nil;
    id<MTLRenderPipelineState>  modes[(int)BlendMode::Count];   // fixed-function blend modes, when first asked
    bool                        tried     = false;
};

struct CustomShader
{
    std::string glsl;
    std::string msl;
    Pipe        pipe;
};

// The vertex and index buffers of one command buffer in flight.
struct Slot
{
    id<MTLBuffer>        vbuf = nil, ibuf = nil;
    size_t               vcur = 0, icur = 0;
    id<MTLCommandBuffer> last = nil;   // the last command buffer committed with this slot's buffers
};

struct Screen   // what the pass at depth 0 draws into
{
    id<MTLTexture> tex = nil;
    int            w = 0, h = 0;
    float          clear[4] = { 0, 0, 0, 0 };
    // P14: `tex` kept last frame's pixels; only `damage` is cleared and drawn.
    bool           partial = false;
    MTLScissorRect damage  = { 0, 0, 0, 0 };
};

struct Ctx
{
    id<MTLDevice>       dev = nil;
    id<MTLCommandQueue> q   = nil;
    id<MTLSamplerState> sampler = nil;
    id<MTLSamplerState> sampler_s[2] = { nil, nil };   // Nearest, Mipmap, made when first asked
    id<MTLFunction>     vert = nil;
    MTLVertexDescriptor* vdesc = nil;
    id<NSObject>        observer = nil;   // MTLCopyAllDevicesWithObserver's: told when a device goes away
    bool                swizzle = false;   // MTLTextureSwizzle (Mac2 family): R8 read as (1, 1, 1, r)

    // Where it presents, if anywhere: the layer of the next frame_begin().
    NativeWindow        win;
    id<CAMetalDrawable> drawable = nil;

    // The command buffer being recorded (a windowed frame's or render_to_rgba's), and its slot.
    id<MTLCommandBuffer> cb = nil;
    Slot                 slots[kSlots];
    int                  slot = 0;
    id<MTLCommandBuffer> last_cb = nil;    // the last one committed: waiting for it waits for the queue

    // Pending uploads: one command buffer of blits, committed before the next frame's.
    id<MTLCommandBuffer>      up_cb = nil;
    id<MTLBlitCommandEncoder> up_blit = nil;

    bool  frame_open    = false;   // a windowed frame is being recorded
    bool  submitted     = false;   // frame_read_rgb() already committed it: frame_end() only presents
    bool  screen_done   = false;   // the drawable has had its clearing pass
    float clear[4] = { 0, 0, 0, 0 };

    // P14: a drawable keeps nothing between frames, so partial redraw draws into this,
    // which does, and blits it whole to the drawable.
    bool           retain_on    = false;
    bool           retain_valid = false;
    id<MTLTexture> retain       = nil;

    std::vector<Tex>      texs;     // id - 1
    std::vector<uint32_t> free_ids;
    Tex                   white;

    Pipe                      pipes[7];   // by EffectKind (1..5) and the main program at 0
    Pipe                      variants[(int)Variant::Count];   // the shader variants, made when first asked
    id<MTLTexture>            backdrop = nil;   // the copy a blend mode reads, grown
    // ShaderEffects with a vertex stage: the pipeline of the stage with the fragment, by both texts.
    std::vector<std::pair<std::string, id<MTLRenderPipelineState>>> vs_pipes;
    Pipe                      passthrough;
    std::vector<CustomShader> customs;

    std::vector<Target>      targets;
    std::vector<CachedLayer> cache;

    // Stencil-then-cover fills: the main program for a pass with a stencil,
    // writing colour and not, and what each StencilMode does with it. Made
    // when first asked.
    id<MTLRenderPipelineState> stencil_pipes[2] = { nil, nil };
    id<MTLDepthStencilState>   stencil_states[6] = { nil, nil, nil, nil, nil, nil };

    int  gen = 1;
    bool ready = false;
    bool loss_requested = false;
};

Ctx& M()
{
    static Ctx c;
    return c;
}

FrameStats g_stats;

// Set from a command buffer's completion handler (another thread) when the device went away.
std::atomic<bool> g_device_gone{ false };
// The device in use, for the device observer (which runs on another thread) to compare with.
std::atomic<void*> g_watched{ nullptr };

//-----------------------------------------------------------------------------
// Command buffers
//-----------------------------------------------------------------------------

id<MTLCommandBuffer> new_command_buffer()
{
    id<MTLCommandBuffer> cb = [M().q commandBuffer];   // retains what it uses: nothing has to be kept alive by hand
    if (!cb)
        return nil;
    [cb addCompletedHandler:^(id<MTLCommandBuffer> done) {
        if (done.status != MTLCommandBufferStatusError)
            return;
        const NSInteger code = done.error ? done.error.code : 0;
#ifdef DIL_IOS
        // The iOS GPU is not removable; an access-revoked error is the app having been suspended with work in flight.
        if (code == MTLCommandBufferErrorAccessRevoked)
            g_device_gone.store(true);
#else
        if (code == MTLCommandBufferErrorDeviceRemoved || code == MTLCommandBufferErrorAccessRevoked)
            g_device_gone.store(true);
#endif
        ::dil::log_error("dil", "metal: a command buffer failed (%ld): %s", (long)code,
                         done.error ? [[done.error localizedDescription] UTF8String] : "");
    }];
    return cb;
}

// Commits the pending uploads, so that whatever is committed after them sees their pixels.
void flush_uploads()
{
    Ctx& c = M();
    if (!c.up_cb)
        return;
    [c.up_blit endEncoding];
    [c.up_cb commit];
    c.last_cb = c.up_cb;
    c.up_blit = nil;
    c.up_cb   = nil;
}

// Waits for everything committed so far (one queue runs its command buffers in order).
void wait_idle()
{
    Ctx& c = M();
    flush_uploads();
    if (c.last_cb)
        [c.last_cb waitUntilCompleted];
    c.last_cb = nil;
    for (Slot& s : c.slots)
        s.last = nil;
}

// Opens the command buffer of a frame or a render_to_rgba(): the next slot, once the GPU is done with it.
bool begin_recording()
{
    Ctx& c = M();
    c.slot  = (c.slot + 1) % kSlots;
    Slot& s = c.slots[c.slot];
    if (s.last)
    {
        [s.last waitUntilCompleted];
        s.last = nil;
    }
    s.vcur = s.icur = 0;
    c.cb = new_command_buffer();
    return c.cb != nil;
}

// Commits the recording (after the uploads it may sample).
void commit_recording()
{
    Ctx& c = M();
    flush_uploads();
    [c.cb commit];
    c.slots[c.slot].last = c.cb;
    c.last_cb            = c.cb;
    c.cb                 = nil;
}

// Bytes into the slot's buffer at a 256-byte boundary; a buffer too small is replaced by a larger one (the
// command buffers already recorded keep the old one alive).
bool slot_write(id<MTLBuffer> __strong& buf, size_t& cursor, const void* data, size_t n, size_t& off)
{
    size_t at = (cursor + 255) & ~(size_t)255;
    if (!buf || at + n > buf.length)
    {
        const size_t size = std::max<size_t>(n * 2, 1 << 20);
        buf = [M().dev newBufferWithLength:size
                                   options:MTLResourceStorageModeShared | MTLResourceCPUCacheModeWriteCombined];
        if (!buf)
            return false;
        at = 0;
    }
    memcpy((char*)buf.contents + at, data, n);
    cursor = at + n;
    off    = at;
    return true;
}

//-----------------------------------------------------------------------------
// Textures
//-----------------------------------------------------------------------------

// How many levels a full mip chain of w x h has.
NSUInteger mip_levels(int w, int h)
{
    NSUInteger n = 1;
    int        m = w > h ? w : h;
    while (m > 1)
    {
        m >>= 1;
        ++n;
    }
    return n;
}

bool make_texture(Tex& t, int w, int h, Format fmt, bool target, bool mips = false)
{
    Ctx& c = M();
    MTLTextureDescriptor* d = [[MTLTextureDescriptor alloc] init];
    d.textureType = MTLTextureType2D;
    d.width       = (NSUInteger)w;
    d.height      = (NSUInteger)h;
    d.mipmapLevelCount = mips ? mip_levels(w, h) : 1;
    d.storageMode = MTLStorageModePrivate;   // the GPU's own; pixels come in and out by blits
    if (target)
    {
        d.pixelFormat = kColor;
        d.usage       = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead;
    }
    else if (fmt == Format::R8 && c.swizzle)
    {
        // One channel, read as white with that channel as the alpha -- premultiplied, (r, r, r, r) -- so a glyph
        // and a filled rectangle share a draw call (the GL backend's texture swizzle).
        d.pixelFormat = MTLPixelFormatR8Unorm;
        d.usage       = MTLTextureUsageShaderRead;
        d.swizzle     = MTLTextureSwizzleChannelsMake(MTLTextureSwizzleRed, MTLTextureSwizzleRed, MTLTextureSwizzleRed,
                                                      MTLTextureSwizzleRed);
    }
    else
    {
        // RGBA8 pictures; and R8 where the GPU has no swizzle, stored as (a, a, a, a).
        d.pixelFormat  = MTLPixelFormatRGBA8Unorm;
        d.usage        = MTLTextureUsageShaderRead;
        t.r8_as_rgba   = fmt == Format::R8;
    }
    t.tex = [c.dev newTextureWithDescriptor:d];
    if (!t.tex)
    {
        complain("newTextureWithDescriptor", "failed");
        return false;
    }
    t.w = w;
    t.h = h;
    return true;
}

// Pixels into a texture: a staging buffer and a blit in the pending upload command buffer. Rows are padded to four
// bytes; null pixels upload zeros (a private texture's first contents are undefined).
bool upload(Tex& t, int x, int y, int w, int h, Format fmt, const void* pixels)
{
    Ctx& c = M();
    if (x < 0 || y < 0 || x + w > t.w || y + h > t.h)
        return false;
    const size_t src_bpp = fmt == Format::R8 ? 1 : 4;
    const size_t dst_bpp = (fmt == Format::R8 && !t.r8_as_rgba) ? 1 : 4;
    const size_t row     = ((size_t)w * dst_bpp + 3) & ~(size_t)3;
    id<MTLBuffer> stage  = [c.dev newBufferWithLength:row * (size_t)h options:MTLResourceStorageModeShared];
    if (!stage)
        return false;
    uint8_t* dst = (uint8_t*)stage.contents;
    memset(dst, 0, row * (size_t)h);
    if (pixels)
    {
        const uint8_t* src = (const uint8_t*)pixels;
        for (int r = 0; r < h; ++r)
        {
            const uint8_t* s = src + (size_t)r * (size_t)w * src_bpp;
            uint8_t*       d = dst + (size_t)r * row;
            if (src_bpp == dst_bpp)
                memcpy(d, s, (size_t)w * src_bpp);
            else   // R8 into RGBA8: white at the byte's alpha, premultiplied
                for (int i = 0; i < w; ++i)
                    d[i * 4] = d[i * 4 + 1] = d[i * 4 + 2] = d[i * 4 + 3] = s[i];
        }
    }
    if (!c.up_cb)
    {
        c.up_cb   = new_command_buffer();
        c.up_blit = c.up_cb ? [c.up_cb blitCommandEncoder] : nil;
        if (!c.up_blit)
        {
            c.up_cb = nil;
            return false;
        }
    }
    [c.up_blit copyFromBuffer:stage
                 sourceOffset:0
            sourceBytesPerRow:row
          sourceBytesPerImage:row * (size_t)h
                   sourceSize:MTLSizeMake((NSUInteger)w, (NSUInteger)h, 1)
                    toTexture:t.tex
             destinationSlice:0
             destinationLevel:0
            destinationOrigin:MTLOriginMake((NSUInteger)x, (NSUInteger)y, 0)];
    return true;
}

Tex* tex_of(TextureId id)
{
    Ctx& c = M();
    if (id == 0 || id > c.texs.size() || !c.texs[id - 1].used)
        return nullptr;
    return &c.texs[id - 1];
}

//-----------------------------------------------------------------------------
// Pipelines
//-----------------------------------------------------------------------------

id<MTLLibrary> compile(const char* src, const char* what)
{
    MTLCompileOptions* o = [[MTLCompileOptions alloc] init];
    o.languageVersion = MTLLanguageVersion2_1;   // what dilc writes
    o.fastMathEnabled = NO;                      // GL's and SPIR-V's arithmetic, for pictures that match theirs
    NSError*       err = nil;
    id<MTLLibrary> lib = [M().dev newLibraryWithSource:[NSString stringWithUTF8String:src] options:o error:&err];
    if (!lib)
        complain(what, err ? [[err localizedDescription] UTF8String] : "the MSL did not compile");
    return lib;
}

id<MTLFunction> function(const char* src, const char* entry)
{
    id<MTLLibrary> lib = compile(src, entry);
    if (!lib)
        return nil;
    id<MTLFunction> f = [lib newFunctionWithName:[NSString stringWithUTF8String:entry]];
    if (!f)
        complain(entry, "no such entry point in its library");
    return f;
}

id<MTLRenderPipelineState> make_pipeline(id<MTLFunction> frag, bool blend, BlendMode mode = BlendMode::Normal,
                                         id<MTLFunction> vert = nil, int stencil = -1)
{
    Ctx& c = M();
    MTLRenderPipelineDescriptor* d = [[MTLRenderPipelineDescriptor alloc] init];
    d.vertexFunction   = vert ? vert : c.vert;
    d.fragmentFunction = frag;
    d.vertexDescriptor = c.vdesc;
    d.rasterSampleCount = 1;
    MTLRenderPipelineColorAttachmentDescriptor* a = d.colorAttachments[0];
    a.pixelFormat = kColor;
    // Premultiplied: ONE, ONE_MINUS_SRC_ALPHA (see the fragment shader's note in dil_gl.cpp).
    a.blendingEnabled             = blend ? YES : NO;
    a.rgbBlendOperation           = MTLBlendOperationAdd;
    a.alphaBlendOperation         = MTLBlendOperationAdd;
    a.sourceRGBBlendFactor        = MTLBlendFactorOne;
    a.destinationRGBBlendFactor   = MTLBlendFactorOneMinusSourceAlpha;
    a.sourceAlphaBlendFactor      = MTLBlendFactorOne;
    a.destinationAlphaBlendFactor = MTLBlendFactorOneMinusSourceAlpha;
    a.writeMask                   = MTLColorWriteMaskAll;
    // layer.blendMode's fixed-function modes, as dil_gl.cpp's set_blend().
    switch (mode)
    {
    case BlendMode::Add:
        a.destinationRGBBlendFactor   = MTLBlendFactorOne;
        a.destinationAlphaBlendFactor = MTLBlendFactorOne;
        break;
    case BlendMode::Multiply:
        a.sourceRGBBlendFactor = MTLBlendFactorDestinationColor;
        break;
    case BlendMode::Screen:
        a.destinationRGBBlendFactor = MTLBlendFactorOneMinusSourceColor;
        break;
    case BlendMode::Lighten:
        a.destinationRGBBlendFactor = MTLBlendFactorOne;
        a.rgbBlendOperation         = MTLBlendOperationMax;
        break;
    default:
    {
        // The Porter-Duff modes: the same factors for alpha.
        BlendFactor s, dd;
        if (porter_duff(mode, s, dd))
        {
            auto f = [](BlendFactor k) {
                switch (k)
                {
                case BlendFactor::Zero:             return MTLBlendFactorZero;
                case BlendFactor::One:              return MTLBlendFactorOne;
                case BlendFactor::SrcAlpha:         return MTLBlendFactorSourceAlpha;
                case BlendFactor::OneMinusSrcAlpha: return MTLBlendFactorOneMinusSourceAlpha;
                case BlendFactor::DstAlpha:         return MTLBlendFactorDestinationAlpha;
                default:                            return MTLBlendFactorOneMinusDestinationAlpha;
                }
            };
            a.sourceRGBBlendFactor = a.sourceAlphaBlendFactor = f(s);
            a.destinationRGBBlendFactor = a.destinationAlphaBlendFactor = f(dd);
        }
        break;
    }
    }
    // A pass with a stencil (stencil-then-cover fills): 0 writes colour, 1
    // only counts.
    if (stencil >= 0)
    {
        d.stencilAttachmentPixelFormat = MTLPixelFormatStencil8;
        if (stencil == 1)
            a.writeMask = MTLColorWriteMaskNone;
    }
    NSError* err = nil;
    id<MTLRenderPipelineState> p = [c.dev newRenderPipelineStateWithDescriptor:d error:&err];
    if (!p)
        complain_ns("newRenderPipelineState", err);
    return p;
}

bool build_pipe(Pipe& p, const char* src, const char* entry, bool blend_too)
{
    p.tried = true;
    p.frag  = function(src, entry);
    if (!p.frag)
        return false;
    p.blend_off = make_pipeline(p.frag, false);
    if (blend_too)
        p.blend_on = make_pipeline(p.frag, true);
    return p.blend_off && (!blend_too || p.blend_on);
}

// The program for an effect kind, made the first time it is asked for (a screen with no effect pays for none).
// Index 0 is the main program, made by init().
Pipe* effect_pipe(EffectKind k)
{
    Ctx& c = M();
    const int i = (int)k;
    if (i < 0 || i >= 7)
        return nullptr;
    Pipe& p = c.pipes[i];
    if (p.tried)
        return p.blend_off ? &p : nullptr;
    switch (k)
    {
    case EffectKind::None:       build_pipe(p, ms::kMslMainFrag, "dil_MainFrag", true); break;
    case EffectKind::Blur:       build_pipe(p, ms::kMslBlurFrag, "dil_BlurFrag", false); break;
    case EffectKind::Shadow:     build_pipe(p, ms::kMslShadowFrag, "dil_ShadowFrag", false); break;
    default: return nullptr;
    }
    return p.blend_off ? &p : nullptr;
}

// The blending pipeline of `p` for a fixed-function blend mode; its own blend_on for Normal.
id<MTLRenderPipelineState> pipe_for(Pipe& p, BlendMode m)
{
    if (m == BlendMode::Normal || blend_needs_shader(m) || !p.frag)
        return p.blend_on;
    if (!p.modes[(int)m])
        p.modes[(int)m] = make_pipeline(p.frag, true, m);
    return p.modes[(int)m] ? p.modes[(int)m] : p.blend_on;
}

// A shader variant's pipeline, from the MSL its feature registered; null when nothing did (the command is
// drawn with the main shader) or it would not build.
Pipe* variant_pipe(Variant v)
{
    Ctx& c = M();
    const int i = (int)v;
    if (i <= 0 || i >= (int)Variant::Count)
        return nullptr;
    Pipe& p = c.variants[i];
    if (p.tried)
        return p.blend_on ? &p : nullptr;
    const VariantShader* s = variant_shader(v);
    if (!s || !s->msl || !s->msl_entry)
        return nullptr;
    build_pipe(p, s->msl, s->msl_entry, true);
    return p.blend_on ? &p : nullptr;
}

// A ShaderEffect's pipeline: its own MSL when dilc embedded it (entry point dil_effect), else the passthrough (the
// layer drawn as it is). Both read the main vertex shader's vUV, [[user(locn0)]], as dil_TexCoord0.
Pipe* custom_pipe(const char* glsl)
{
    Ctx& c = M();
    const std::string key = glsl ? glsl : "";
    for (CustomShader& s : c.customs)
        if (s.glsl == key)
        {
            if (!s.pipe.tried)
                build_pipe(s.pipe, s.msl.c_str(), "dil_effect", false);
            return s.pipe.blend_off ? &s.pipe : nullptr;
        }
    Pipe& p = c.passthrough;
    if (!p.tried)
    {
        build_pipe(p, ms::kMslEffectPassthroughFrag, "dil_EffectPassthroughFrag", false);
        complain("ShaderEffect", "no MSL for this shader (build the app with dilc --msl-embed): drawing the layer unchanged");
    }
    return p.blend_off ? &p : nullptr;
}

//-----------------------------------------------------------------------------
// Targets (the layers' textures)
//-----------------------------------------------------------------------------

int take_target(int w, int h, bool mips = false)
{
    Ctx& c = M();
    if (w <= 0 || h <= 0)
        return -1;
    if (w > kMaxTarget) w = kMaxTarget;
    if (h > kMaxTarget) h = kMaxTarget;
    for (size_t i = 0; i < c.targets.size(); ++i)
        if (!c.targets[i].busy && !c.targets[i].held && c.targets[i].t.w == w && c.targets[i].t.h == h &&
            c.targets[i].mips == mips)
        {
            c.targets[i].busy = true;
            c.targets[i].idle = 0;
            return (int)i;
        }
    Target t;
    t.mips = mips;
    if (!make_texture(t.t, w, h, Format::RGBA8, true, mips))
        return -1;
    t.t.used = true;
    t.busy   = true;
    c.targets.push_back(t);
    return (int)c.targets.size() - 1;
}

void free_targets()
{
    for (Target& t : M().targets)
        t.busy = false;
}

// Target `t`'s stencil, made the first time a pass needs one. False when it
// cannot be had; the pass's stencil commands are then not drawn.
bool attach_stencil(Target& t)
{
    if (t.stencil)
        return true;
    MTLTextureDescriptor* d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatStencil8
                                                                                 width:(NSUInteger)t.t.w
                                                                                height:(NSUInteger)t.t.h
                                                                             mipmapped:NO];
    d.usage       = MTLTextureUsageRenderTarget;
    d.storageMode = MTLStorageModePrivate;
    t.stencil     = [M().dev newTextureWithDescriptor:d];
    if (!t.stencil)
        complain("layer stencil", "no texture");
    return t.stencil != nil;
}

// What StencilMode `m` does with the stencil: see dil_gl.cpp's set_stencil().
id<MTLDepthStencilState> stencil_state(StencilMode m)
{
    Ctx& c = M();
    const int i = (int)m;
    if (i < 0 || i >= 6)
        return nil;
    if (c.stencil_states[i])
        return c.stencil_states[i];
    MTLDepthStencilDescriptor* d = [[MTLDepthStencilDescriptor alloc] init];
    d.depthCompareFunction = MTLCompareFunctionAlways;
    d.depthWriteEnabled    = NO;
    if (m != StencilMode::None)
    {
        MTLStencilDescriptor* f = [[MTLStencilDescriptor alloc] init];
        MTLStencilDescriptor* b = [[MTLStencilDescriptor alloc] init];
        MTLStencilDescriptor* both[2] = { f, b };
        for (MTLStencilDescriptor* s : both)
        {
            s.stencilCompareFunction    = MTLCompareFunctionAlways;
            s.stencilFailureOperation   = MTLStencilOperationKeep;
            s.depthFailureOperation     = MTLStencilOperationKeep;
            s.depthStencilPassOperation = MTLStencilOperationKeep;
            s.readMask                  = 0xFF;
            s.writeMask                 = 0xFF;
            switch (m)
            {
            case StencilMode::FillNonZero:
                // A layer's rows run the other way, which turns every
                // triangle over and leaves the count's being 0 or not as it was.
                s.depthStencilPassOperation = s == f ? MTLStencilOperationIncrementWrap : MTLStencilOperationDecrementWrap;
                break;
            case StencilMode::FillEvenOdd:
                s.depthStencilPassOperation = MTLStencilOperationInvert;
                s.writeMask                 = 0x01;
                break;
            case StencilMode::Fringe:
                s.stencilCompareFunction = MTLCompareFunctionEqual;
                s.writeMask              = 0x00;
                break;
            case StencilMode::CoverNonZero:
            case StencilMode::CoverEvenOdd:
                s.stencilCompareFunction    = MTLCompareFunctionNotEqual;
                s.readMask                  = m == StencilMode::CoverNonZero ? 0xFF : 0x01;
                s.depthStencilPassOperation = MTLStencilOperationZero;
                s.stencilFailureOperation   = MTLStencilOperationZero;
                break;
            default:
                break;
            }
        }
        d.frontFaceStencil = f;
        d.backFaceStencil  = b;
    }
    c.stencil_states[i] = [c.dev newDepthStencilStateWithDescriptor:d];
    return c.stencil_states[i];
}

// The main program for a pass with a stencil: `counting`, it writes no colour.
id<MTLRenderPipelineState> stencil_pipe(bool counting, id<MTLFunction> frag)
{
    Ctx& c = M();
    const int i = counting ? 1 : 0;
    if (!c.stencil_pipes[i] && frag)
        c.stencil_pipes[i] = make_pipeline(frag, true, BlendMode::Normal, nil, i);
    return c.stencil_pipes[i];
}

void trim_targets()
{
    Ctx& c = M();
    std::vector<int>    remap(c.targets.size(), -1);
    std::vector<Target> kept;
    kept.reserve(c.targets.size());
    for (size_t i = 0; i < c.targets.size(); ++i)
    {
        Target& t = c.targets[i];
        if (t.held || t.busy)
            t.idle = 0;
        else
            ++t.idle;
        if (t.idle <= 60)
        {
            remap[i] = (int)kept.size();
            kept.push_back(t);
        }
        // else let go: a command buffer still in flight keeps the texture alive until it is done
    }
    c.targets.swap(kept);
    for (CachedLayer& cl : c.cache)
        cl.target = cl.target >= 0 ? remap[(size_t)cl.target] : -1;
}

//-----------------------------------------------------------------------------
// Setup and teardown
//-----------------------------------------------------------------------------

CAMetalLayer* layer_of(const NativeWindow& w)
{
    if (w.kind != NativeWindow::Kind::Metal || !w.surface)
        return nil;
    return (__bridge CAMetalLayer*)w.surface;
}

bool listed(id<MTLDevice> d, NSArray<id<MTLDevice>>* all)
{
    for (id<MTLDevice> a in all)
        if (a == d)
            return true;
    return false;
}

// The device: the layer's when it has one (the host made it with MTLCreateSystemDefaultDevice), else the one
// DIL_METAL_DEVICE names (a substring of its name), else the system's default, else any. `all` is the devices
// there are now: one that went away (an eGPU unplugged) is no longer among them.
id<MTLDevice> pick_device(NSArray<id<MTLDevice>>* all)
{
    CAMetalLayer* layer = layer_of(M().win);
    if (layer && layer.device && listed(layer.device, all))
        return layer.device;
    const char* want = getenv("DIL_METAL_DEVICE");
    if (want && *want)
    {
        for (id<MTLDevice> d in all)
            if (strstr([d.name UTF8String], want))
                return d;
        ::dil::log_info("dil", "metal: no device named like \"%s\" (DIL_METAL_DEVICE)", want);
    }
    id<MTLDevice> d = MTLCreateSystemDefaultDevice();
    if (d && listed(d, all))
        return d;
    return all.count ? all[0] : nil;
}

void teardown(bool device_ok)
{
    Ctx& c = M();
    if (device_ok && c.dev)
    {
        if (c.cb)   // recorded and never committed: nothing of it runs
            c.cb = nil;
        wait_idle();
    }
#ifndef DIL_IOS
    if (c.observer)
        MTLRemoveDeviceObserver(c.observer);
#endif
    g_watched.store(nullptr);
    const int          gen = c.gen;
    const NativeWindow win = c.win;
    // The shaders registered by generated code survive a rebuild: they are registered once.
    std::vector<CustomShader> keep;
    for (CustomShader& s : c.customs)
    {
        CustomShader k;
        k.glsl = s.glsl;
        k.msl  = s.msl;
        keep.push_back(std::move(k));
    }
    // ARC lets go of every texture, buffer, pipeline and the device; command buffers in flight keep what they use.
    c         = Ctx{};
    c.gen     = gen;
    c.win     = win;
    c.customs = std::move(keep);
    g_device_gone.store(false);
}

} // namespace

//-----------------------------------------------------------------------------
// The public surface of the backend
//-----------------------------------------------------------------------------

int  generation() { return M().gen; }
bool ready() { return M().ready; }
const FrameStats& last_stats() { return g_stats; }
void set_native_window(const NativeWindow& w) { M().win = w; }
void simulate_loss() { M().loss_requested = true; }

void register_shader(const char* glsl, const char* msl)
{
    Ctx& c = M();
    if (!msl)
        return;
    const std::string key = glsl ? glsl : "";
    for (const CustomShader& s : c.customs)
        if (s.glsl == key)
            return;
    CustomShader s;
    s.glsl = key;
    s.msl  = msl;
    c.customs.push_back(std::move(s));
}

bool init()
{
    Ctx& c = M();
    if (c.ready)
        return true;
    @autoreleasepool
    {
        // The devices there are, and a word when one of them goes away (Apple's way of saying "device lost").
        id<NSObject>            observer = nil;
#ifdef DIL_IOS
        // An iPhone or iPad has the one GPU and it is never taken away: no observer, and the system's default is
        // the whole list.
        id<MTLDevice> only = MTLCreateSystemDefaultDevice();
        NSArray<id<MTLDevice>>* all = only ? @[ only ] : @[];
#else
        NSArray<id<MTLDevice>>* all = MTLCopyAllDevicesWithObserver(&observer, ^(id<MTLDevice> d, MTLDeviceNotificationName n) {
            if ((__bridge void*)d == g_watched.load() &&
                (n == MTLDeviceWasRemovedNotification || n == MTLDeviceRemovalRequestedNotification))
                g_device_gone.store(true);
        });
#endif
        c.observer = observer;
        c.dev      = pick_device(all);
        g_watched.store((__bridge void*)c.dev);
        if (!c.dev)
        {
            ::dil::log_info("dil", "metal: no device");
            teardown(false);
            return false;
        }
        c.q = [c.dev newCommandQueue];
        if (!c.q)
        {
            complain("newCommandQueue", "failed");
            teardown(false);
            return false;
        }
        // R8 read as (1, 1, 1, r) by the texture itself where the GPU can (macOS 10.15+, the Mac2 family);
        // elsewhere the bytes are widened to RGBA8 on upload.
        c.swizzle = [c.dev supportsFamily:MTLGPUFamilyMac2] || [c.dev supportsFamily:MTLGPUFamilyApple1];

        MTLSamplerDescriptor* sd = [[MTLSamplerDescriptor alloc] init];
        sd.minFilter    = MTLSamplerMinMagFilterLinear;
        sd.magFilter    = MTLSamplerMinMagFilterLinear;
        sd.mipFilter    = MTLSamplerMipFilterNotMipmapped;
        sd.sAddressMode = MTLSamplerAddressModeClampToEdge;
        sd.tAddressMode = MTLSamplerAddressModeClampToEdge;
        sd.rAddressMode = MTLSamplerAddressModeClampToEdge;
        sd.normalizedCoordinates = YES;
        c.sampler = [c.dev newSamplerStateWithDescriptor:sd];

        // DrawVert: pos (float2), uv (float2), col (RGBA8, byte 0 red) -- [[attribute(0..2)]] from buffer 0.
        c.vdesc = [[MTLVertexDescriptor alloc] init];
        c.vdesc.attributes[0].format      = MTLVertexFormatFloat2;
        c.vdesc.attributes[0].offset      = offsetof(DrawVert, pos);
        c.vdesc.attributes[0].bufferIndex = 0;
        c.vdesc.attributes[1].format      = MTLVertexFormatFloat2;
        c.vdesc.attributes[1].offset      = offsetof(DrawVert, uv);
        c.vdesc.attributes[1].bufferIndex = 0;
        c.vdesc.attributes[2].format      = MTLVertexFormatUChar4Normalized;
        c.vdesc.attributes[2].offset      = offsetof(DrawVert, col);
        c.vdesc.attributes[2].bufferIndex = 0;
        c.vdesc.layouts[0].stride         = sizeof(DrawVert);
        c.vdesc.layouts[0].stepFunction   = MTLVertexStepFunctionPerVertex;
        c.vdesc.layouts[0].stepRate       = 1;

        // The shared vertex shader and the main program now, so that a GPU whose compiler refuses them fails here
        // and the host falls back to GL; the effects' programs are made when first asked for.
        c.vert = c.sampler ? function(ms::kMslMainVert, "dil_MainVert") : nil;
        if (!c.vert || !effect_pipe(EffectKind::None))
        {
            teardown(false);
            return false;
        }

        // Something to sample when a command has no texture.
        const uint32_t one = 0xFFFFFFFFu;
        if (!make_texture(c.white, 1, 1, Format::RGBA8, false) || !upload(c.white, 0, 0, 1, 1, Format::RGBA8, &one))
        {
            teardown(false);
            return false;
        }
        c.white.used = true;
        flush_uploads();

        CAMetalLayer* layer = layer_of(c.win);
#ifdef DIL_IOS
        ::dil::log_info("dil", "Metal: %s (%s)", [c.dev.name UTF8String], layer ? "Apple GPU" : "Apple GPU, headless");
#else
        ::dil::log_info("dil", "Metal: %s (%s%s)", [c.dev.name UTF8String],
                        [c.dev isLowPower] ? "integrated" : [c.dev isRemovable] ? "external" : "discrete",
                        layer ? "" : ", headless");
#endif
        c.ready = true;
    }
    return true;
}

void shutdown()
{
    if (M().ready || M().dev)
        @autoreleasepool
        {
            teardown(true);
        }
}

void lost()
{
    // The device is gone: let go of everything without waiting for it, a new generation so whoever kept pixels
    // uploads them again, and not ready: the host's next frame_begin() builds it all again.
    Ctx& c = M();
    const int gen = c.gen + 1;
    @autoreleasepool
    {
        teardown(false);
    }
    M().gen = gen;
}

//-----------------------------------------------------------------------------
// Textures, public
//-----------------------------------------------------------------------------

TextureId create_texture(int w, int h, Format fmt, const void* pixels)
{
    Ctx& c = M();
    if (!c.ready || w <= 0 || h <= 0 || w > kMaxTexture || h > kMaxTexture)
        return 0;
    Tex t;
    @autoreleasepool
    {
        if (!make_texture(t, w, h, fmt, false) || !upload(t, 0, 0, w, h, fmt, pixels))
            return 0;
    }
    t.used = true;
    uint32_t id;
    if (!c.free_ids.empty())
    {
        id = c.free_ids.back();
        c.free_ids.pop_back();
        c.texs[id - 1] = t;
    }
    else
    {
        c.texs.push_back(t);
        id = (uint32_t)c.texs.size();
    }
    return (TextureId)id;
}

void update_texture(TextureId tex, int x, int y, int w, int h, Format fmt, const void* pixels)
{
    note_texture(tex);   // a layer that drew it is stale (B2)
    Tex* t = tex_of(tex);
    if (!M().ready || !t || w <= 0 || h <= 0)
        return;
    @autoreleasepool
    {
        upload(*t, x, y, w, h, fmt, pixels);
    }
}

bool make_mipmapped(TextureId tex)
{
    Ctx& c = M();
    Tex* t = tex_of(tex);
    // RGBA8 pictures only, as D3D11's: an R8 texture (swizzled, or stored as RGBA) cannot be blitted into an
    // RGBA8 copy -- a blit wants the same pixel format on both sides.
    if (!c.ready || !t || t->r8_as_rgba || t->tex.pixelFormat != MTLPixelFormatRGBA8Unorm)
        return false;
    if (t->tex.mipmapLevelCount > 1)
        return true;
    // A texture of one level cannot grow more: a new one with the whole chain,
    // level 0 copied across in the pending upload blits (after the pixels that
    // are still on their way), the rest made from it.
    Tex n;
    if (!make_texture(n, t->w, t->h, Format::RGBA8, false, true))
        return false;
    if (!c.up_cb)
    {
        c.up_cb   = new_command_buffer();
        c.up_blit = c.up_cb ? [c.up_cb blitCommandEncoder] : nil;
        if (!c.up_blit)
        {
            c.up_cb = nil;
            return false;
        }
    }
    [c.up_blit copyFromTexture:t->tex
                   sourceSlice:0
                   sourceLevel:0
                  sourceOrigin:MTLOriginMake(0, 0, 0)
                    sourceSize:MTLSizeMake((NSUInteger)t->w, (NSUInteger)t->h, 1)
                     toTexture:n.tex
              destinationSlice:0
              destinationLevel:0
             destinationOrigin:MTLOriginMake(0, 0, 0)];
    [c.up_blit generateMipmapsForTexture:n.tex];
    t->tex = n.tex;
    return true;
}

void destroy_texture(TextureId tex)
{
    note_texture(tex);   // a layer that drew it is stale (B2)
    Ctx& c = M();
    Tex* t = tex_of(tex);
    if (!c.ready || !t)
        return;
    *t = Tex{};   // the command buffers that sample it keep it until they are done
    c.free_ids.push_back((uint32_t)tex);
}

//-----------------------------------------------------------------------------
// Drawing
//-----------------------------------------------------------------------------

namespace {

void ortho(float x0, float y0, float x1, float y1, float out[16])
{
    // y0 (row 0, the top) -> +1, y1 -> -1: GL's unflipped projection, which is Metal's for every target.
    const float L = x0, R = x1, T = y0, B = y1;
    const float m[16] = {
        2.0f / (R - L), 0.0f,           0.0f, 0.0f,
        0.0f,           2.0f / (T - B), 0.0f, 0.0f,
        0.0f,           0.0f,           1.0f, 0.0f,
        (R + L) / (L - R), (T + B) / (B - T), 0.0f, 1.0f,
    };
    memcpy(out, m, sizeof m);
}

struct FragBlock
{
    uint8_t d[kFragBytes];
};

// The built-in fragment block (std140; the offsets come from the header dilc wrote).
FragBlock frag_block(const EffectParams* fx, int w, int h, float step_x, float step_y, bool premul,
                     const VariantParams* vp = nullptr)
{
    FragBlock b;
    memset(b.d, 0, sizeof b.d);
    // A variant's 64 bytes: uP0..uP3 sit one after another in the block.
    if (vp)
        memcpy(b.d + ms::kFragUniform_uP0, vp->p, sizeof vp->p);
    auto f1 = [&](uint32_t off, float v) { memcpy(b.d + off, &v, 4); };
    f1(ms::kFragUniform_uStep, step_x);
    f1(ms::kFragUniform_uStep + 4, step_y);
    f1(ms::kFragUniform_uPremulSrc, premul ? 1.0f : 0.0f);
    if (fx)
    {
        f1(ms::kFragUniform_uRadius, fx->radius);
        f1(ms::kFragUniform_uAmount, fx->amount);
        f1(ms::kFragUniform_uColor,      (float)(fx->color         & 0xFFu) / 255.0f);
        f1(ms::kFragUniform_uColor + 4,  (float)((fx->color >> 8)  & 0xFFu) / 255.0f);
        f1(ms::kFragUniform_uColor + 8,  (float)((fx->color >> 16) & 0xFFu) / 255.0f);
        f1(ms::kFragUniform_uColor + 12, (float)((fx->color >> 24) & 0xFFu) / 255.0f);
        f1(ms::kFragUniform_uOffset,     w > 0 ? fx->offset_x / (float)w : 0.0f);
        f1(ms::kFragUniform_uOffset + 4, h > 0 ? fx->offset_y / (float)h : 0.0f);
    }
    return b;
}

// A ShaderEffect's block, DilEffectU: { float4 u[4]; float dil_Opacity; } (80 bytes).
FragBlock custom_block(const CustomEffect* ce)
{
    FragBlock b;
    memset(b.d, 0, sizeof b.d);
    if (ce)
        memcpy(b.d, ce->u, sizeof ce->u);
    const float opacity = 1.0f;
    memcpy(b.d + 64, &opacity, 4);
    return b;
}

struct Recorder
{
    id<MTLRenderCommandEncoder> enc      = nil;
    id<MTLRenderPipelineState>  cur_pipe = nil;
};

// A render pass into `tex`, cleared, with the viewport and the scissor over all of it; and `stencil`, when
// there is one, cleared to 0 and not kept.
void begin_pass(Recorder& r, id<MTLTexture> tex, const float clear[4], id<MTLTexture> stencil = nil)
{
    MTLRenderPassDescriptor* rp = [MTLRenderPassDescriptor renderPassDescriptor];
    rp.colorAttachments[0].texture     = tex;
    rp.colorAttachments[0].loadAction  = MTLLoadActionClear;
    rp.colorAttachments[0].storeAction = MTLStoreActionStore;
    rp.colorAttachments[0].clearColor  = MTLClearColorMake(clear[0], clear[1], clear[2], clear[3]);
    if (stencil)
    {
        rp.stencilAttachment.texture      = stencil;
        rp.stencilAttachment.loadAction   = MTLLoadActionClear;
        rp.stencilAttachment.storeAction  = MTLStoreActionDontCare;
        rp.stencilAttachment.clearStencil = 0;
    }
    r.enc      = [M().cb renderCommandEncoderWithDescriptor:rp];
    r.cur_pipe = nil;
    if (!r.enc)
        return;
    const MTLViewport vp = { 0.0, 0.0, (double)tex.width, (double)tex.height, 0.0, 1.0 };
    [r.enc setViewport:vp];
    const MTLScissorRect sc = { 0, 0, tex.width, tex.height };
    [r.enc setScissorRect:sc];
    [r.enc setCullMode:MTLCullModeNone];
    [r.enc setFragmentSamplerState:M().sampler atIndex:0];
}

// The sampler state for a command's Sampler: Linear is the one
// every pass starts with; the other two are made the first time one is asked.
id<MTLSamplerState> sampler_for(Sampler s)
{
    Ctx& c = M();
    if (s == Sampler::Linear)
        return c.sampler;
    const int k = s == Sampler::Nearest ? 0 : 1;
    if (!c.sampler_s[k])
    {
        MTLSamplerDescriptor* sd = [[MTLSamplerDescriptor alloc] init];
        sd.minFilter    = k == 0 ? MTLSamplerMinMagFilterNearest : MTLSamplerMinMagFilterLinear;
        sd.magFilter    = k == 0 ? MTLSamplerMinMagFilterNearest : MTLSamplerMinMagFilterLinear;
        sd.mipFilter    = k == 0 ? MTLSamplerMipFilterNotMipmapped : MTLSamplerMipFilterLinear;
        sd.sAddressMode = MTLSamplerAddressModeClampToEdge;
        sd.tAddressMode = MTLSamplerAddressModeClampToEdge;
        sd.rAddressMode = MTLSamplerAddressModeClampToEdge;
        sd.normalizedCoordinates = YES;
        c.sampler_s[k] = [c.dev newSamplerStateWithDescriptor:sd];
        if (!c.sampler_s[k])
            return c.sampler;
    }
    return c.sampler_s[k];
}

// begin_pass(), loading what `tex` holds rather than clearing it (re-opened after a backdrop copy).
void reopen_pass(Recorder& r, id<MTLTexture> tex)
{
    MTLRenderPassDescriptor* rp = [MTLRenderPassDescriptor renderPassDescriptor];
    rp.colorAttachments[0].texture     = tex;
    rp.colorAttachments[0].loadAction  = MTLLoadActionLoad;
    rp.colorAttachments[0].storeAction = MTLStoreActionStore;
    r.enc      = [M().cb renderCommandEncoderWithDescriptor:rp];
    r.cur_pipe = nil;
    if (!r.enc)
        return;
    const MTLViewport vp = { 0.0, 0.0, (double)tex.width, (double)tex.height, 0.0, 1.0 };
    [r.enc setViewport:vp];
    [r.enc setCullMode:MTLCullModeNone];
    [r.enc setFragmentSamplerState:M().sampler atIndex:0];
}

void end_pass(Recorder& r)
{
    if (r.enc)
        [r.enc endEncoding];
    r.enc      = nil;
    r.cur_pipe = nil;
}

void use_pipe(Recorder& r, id<MTLRenderPipelineState> p)
{
    if (p != r.cur_pipe)
    {
        [r.enc setRenderPipelineState:p];
        r.cur_pipe = p;
    }
}

// An effect pass's quad: the whole of a target, in its own coordinates, sampling the whole of another.
void draw_fx_quad(Recorder& r, int w, int h)
{
    DrawVert q[6];
    const float W = (float)w, H = (float)h;
    const Vec2 p[6]  = { { 0, 0 }, { W, 0 }, { W, H }, { W, H }, { 0, H }, { 0, 0 } };
    const Vec2 uv[6] = { { 0, 0 }, { 1, 0 }, { 1, 1 }, { 1, 1 }, { 0, 1 }, { 0, 0 } };
    for (int i = 0; i < 6; ++i)
    {
        q[i].pos = p[i];
        q[i].uv  = uv[i];
        q[i].col = 0xFFFFFFFFu;   // not tinted
    }
    [r.enc setVertexBytes:q length:sizeof q atIndex:0];
    [r.enc drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:6];
}

// P14: the damage of a partial screen, cleared by an opaque quad of the clear colour. Inside a pass on
// `screen` whose projection is the screen's.
void clear_damage(Recorder& rec, const Screen& screen)
{
    if (!rec.enc || !screen.partial || screen.damage.width == 0 || screen.damage.height == 0)
        return;
    Pipe* main = effect_pipe(EffectKind::None);
    if (!main)
        return;
    const FragBlock f0 = frag_block(nullptr, 0, 0, 0, 0, false);
    [rec.enc setScissorRect:screen.damage];
    use_pipe(rec, main->blend_off);
    [rec.enc setFragmentBytes:f0.d length:kFragBytes atIndex:0];
    [rec.enc setFragmentTexture:M().white.tex atIndex:0];
    DrawVert q[6];
    const float W = (float)screen.w, H = (float)screen.h;
    const Vec2  pq[6] = { { 0, 0 }, { W, 0 }, { W, H }, { W, H }, { 0, H }, { 0, 0 } };
    auto ch = [](float v) { return (uint32_t)(v <= 0.0f ? 0 : v >= 1.0f ? 255 : (int)(v * 255.0f + 0.5f)); };
    const uint32_t col = ch(screen.clear[0]) | ch(screen.clear[1]) << 8 | ch(screen.clear[2]) << 16 |
                         ch(screen.clear[3]) << 24;
    for (int i = 0; i < 6; ++i)
    {
        q[i].pos = pq[i];
        q[i].uv  = Vec2(0, 0);
        q[i].col = col;
    }
    [rec.enc setVertexBytes:q length:sizeof q atIndex:0];
    [rec.enc drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:6];
}

// Everything render() and render_to_rgba() share: records the draw list into the current command buffer, the
// depth-0 pass going into `screen`.
void draw_list(const DrawList& dl, const Screen& screen, bool& screen_done)
{
    Ctx& c = M();
    Recorder rec;
    const int fb_w = screen.w, fb_h = screen.h;
    g_stats = FrameStats{};

    // The frame's vertices and indices, once, into this command buffer's slot.
    Slot&        slot = c.slots[c.slot];
    const size_t vb = dl.vertices().size() * sizeof(DrawVert), ib = dl.indices().size() * sizeof(DrawIdx);
    size_t       voff = 0, ioff = 0;
    if (vb == 0 || ib == 0 || !slot_write(slot.vbuf, slot.vcur, dl.vertices().data(), vb, voff) ||
        !slot_write(slot.ibuf, slot.icur, dl.indices().data(), ib, ioff))
        return;
    id<MTLBuffer> vbuf = slot.vbuf, ibuf = slot.ibuf;

    const std::vector<DrawPass>& passes = dl.passes();
    free_targets();
    std::vector<int> made(passes.size(), -1);
    // The depths there are, deepest first (pass_levels()): not every number
    // down from the deepest, which is past 1000 with a detached layer.
    std::vector<int> levels;
    pass_levels(passes, levels);

    //-- which layers are the same as last frame (see dil_gl.cpp) -----------
    const std::vector<DrawCmd>&  cmds = dl.commands();
    const std::vector<DrawVert>& vtx  = dl.vertices();
    const std::vector<DrawIdx>&  idx  = dl.indices();
    std::vector<std::vector<int>> of_pass(passes.size());
    std::vector<int>              back_by(passes.size(), -1);
    for (size_t ci = 0; ci < cmds.size(); ++ci)
    {
        const DrawCmd& cm = cmds[ci];
        if (cm.pass >= 0 && (size_t)cm.pass < passes.size())
            of_pass[(size_t)cm.pass].push_back((int)ci);
        if (cm.tex_pass > 0 && (size_t)cm.tex_pass < passes.size())
            back_by[(size_t)cm.tex_pass] = (int)ci;
    }
    std::vector<uint64_t> key(passes.size(), 0);
    std::vector<char>     hit(passes.size(), 0);
    layer_keys(dl, of_pass, back_by, key);
    // Last frame's texture for every layer whose key holds, found by
    // what drew it rather than by its number this frame.
    match_layers(dl, key, c.cache, c.targets, hit, made);

    const float transparent[4] = { 0, 0, 0, 0 };

    for (const int level : levels)
    {
        for (size_t pi = 0; pi < passes.size(); ++pi)
        {
            const DrawPass& p = passes[pi];
            if (p.depth != level)
                continue;
            if (hit[pi])
            {
                ++g_stats.layers_cached;
                continue;
            }
            if (pi > 0)
                ++g_stats.layers_drawn;

            float proj[16];
            int   tw = fb_w, th = fb_h;   // the target's size: the scissor may not leave it
            bool  stencil_ok = false;     // this pass's target has a stencil
            if (pi == 0)
            {
                if (screen.partial)
                    reopen_pass(rec, screen.tex);   // the rest holds last frame
                else
                    begin_pass(rec, screen.tex, screen.clear);
                screen_done = true;
                ortho(0.0f, 0.0f, (float)fb_w, (float)fb_h, proj);
            }
            else
            {
                // layer.textureSize: a texture of its own size, the box drawn scaled to fill it.
                const int vw = p.tex_w > 0 ? p.tex_w : (int)(p.box.x1 - p.box.x0 + 0.5f);
                const int vh = p.tex_h > 0 ? p.tex_h : (int)(p.box.y1 - p.box.y0 + 0.5f);
                const int ti = take_target(vw, vh);
                made[pi] = ti;
                if (ti < 0)
                    continue;
                tw = c.targets[(size_t)ti].t.w;
                th = c.targets[(size_t)ti].t.h;
                // Stencil-then-cover fills count in a stencil of the layer's
                // own, from 0, through the pipelines made for one.
                Target& t  = c.targets[(size_t)ti];
                stencil_ok = p.stencil && attach_stencil(t);
                begin_pass(rec, t.t.tex, transparent, stencil_ok ? t.stencil : nil);
                ortho(p.box.x0, p.box.y0, p.box.x1, p.box.y1, proj);
            }
            if (!rec.enc)
                continue;

            Pipe* main = effect_pipe(EffectKind::None);
            if (!main)
            {
                end_pass(rec);
                continue;
            }
            const FragBlock f0 = frag_block(nullptr, 0, 0, 0, 0, false), f1 = frag_block(nullptr, 0, 0, 0, 0, true);
            [rec.enc setVertexBytes:proj length:kVertBytes atIndex:1];
            if (pi == 0)
                clear_damage(rec, screen);

            use_pipe(rec, stencil_ok ? stencil_pipe(false, main->frag) : main->blend_on);
            [rec.enc setVertexBuffer:vbuf offset:voff atIndex:0];
            int bound_premul = -1;
            Sampler bound_sampler = Sampler::Linear;   // begin_pass() set the Linear one

            // This pass's commands only (of_pass, as dil_gl.cpp walks them):
            // every command for every pass was passes x commands a frame.
            for (int ci : of_pass[pi])
            {
                const DrawCmd& cmd = dl.commands()[(size_t)ci];
                if (cmd.elem_count == 0 || cmd.clip.empty())
                    continue;
                // A fill by stencil and cover where there is no stencil would
                // cover its whole box: not drawn at all instead.
                if (cmd.stencil != StencilMode::None && !stencil_ok)
                    continue;
                const float ox = (pi == 0) ? 0.0f : p.box.x0;
                const float oy = (pi == 0) ? 0.0f : p.box.y0;
                // Whole pixels, rounded outward (see dil_gl.cpp). Metal's rows count from the top for both.
                // Box pixels to target pixels: 1 unless the layer has a texture size of its own.
                const float kx = pi == 0 ? 1.0f : (float)tw / (p.box.x1 - p.box.x0);
                const float ky = pi == 0 ? 1.0f : (float)th / (p.box.y1 - p.box.y0);
                const float fx0 = floorf((cmd.clip.x0 - ox) * kx), fx1 = ceilf((cmd.clip.x1 - ox) * kx);
                const float fy0 = floorf((cmd.clip.y0 - oy) * ky), fy1 = ceilf((cmd.clip.y1 - oy) * ky);
                int x = (int)fx0, y = (int)fy0, w = (int)(fx1 - fx0), h = (int)(fy1 - fy0);
                if (w <= 0 || h <= 0)
                    continue;
                // Metal refuses a scissor that leaves the target (and an empty one is nothing to draw).
                if (x < 0) { w += x; x = 0; }
                if (y < 0) { h += y; y = 0; }
                if (x + w > tw) w = tw - x;
                if (y + h > th) h = th - y;
                // P14: the screen's commands only inside the damage.
                if (pi == 0 && screen.partial)
                {
                    const int dx0 = (int)screen.damage.x, dy0 = (int)screen.damage.y;
                    const int dx1 = dx0 + (int)screen.damage.width, dy1 = dy0 + (int)screen.damage.height;
                    const int nx0 = std::max(x, dx0), ny0 = std::max(y, dy0);
                    const int nx1 = std::min(x + w, dx1), ny1 = std::min(y + h, dy1);
                    x = nx0;
                    y = ny0;
                    w = nx1 - nx0;
                    h = ny1 - ny0;
                }
                if (w <= 0 || h <= 0)
                    continue;
                const MTLScissorRect sc = { (NSUInteger)x, (NSUInteger)y, (NSUInteger)w, (NSUInteger)h };
                [rec.enc setScissorRect:sc];

                const Tex* tx = nullptr;
                bool premul;
                if (cmd.tex_pass >= 0)
                {
                    const int ti = (size_t)cmd.tex_pass < made.size() ? made[(size_t)cmd.tex_pass] : -1;
                    if (ti < 0)
                        continue;
                    tx     = &c.targets[(size_t)ti].t;
                    premul = true;
                }
                else
                {
                    tx = cmd.tex ? tex_of(cmd.tex) : nullptr;
                    if (!tx)
                        tx = &c.white;
                    premul = false;
                }
                // How the texture is sampled.
                if (cmd.sampler != bound_sampler)
                {
                    [rec.enc setFragmentSamplerState:sampler_for(cmd.sampler) atIndex:0];
                    bound_sampler = cmd.sampler;
                }

                // A layer drawn back with a blend mode that reads the backdrop: the encoder
                // is ended, the target under the quad blitted into the backdrop, a new one opened loading
                // what is there, and the BlendShader writes the finished pixels, blending off.
                Pipe* bpipe = cmd.tex_pass >= 0 && blend_needs_shader(cmd.blend) ? variant_pipe(Variant::BlendShader) : nullptr;
                if (bpipe && bpipe->blend_off)
                {
                    const DrawIdx q = dl.indices()[cmd.idx_offset];
                    auto corner = [&](DrawIdx i) {
                        const Vec2 v = dl.vertices()[i].pos;
                        return Vec2((v.x - ox) * kx, (v.y - oy) * ky);
                    };
                    BackdropRegion br;
                    id<MTLTexture> cur = pi == 0 ? screen.tex : c.targets[(size_t)made[pi]].t.tex;
                    if (cur && backdrop_region(corner(q), corner(q + 1), corner(q + 3), x, y, x + w, y + h, tw, th, br))
                    {
                        if (!c.backdrop || (int)c.backdrop.width < br.w || (int)c.backdrop.height < br.h)
                        {
                            MTLTextureDescriptor* d = [[MTLTextureDescriptor alloc] init];
                            d.textureType = MTLTextureType2D;
                            d.pixelFormat = kColor;
                            d.width       = (NSUInteger)((std::max(br.w, 1) + 63) & ~63);
                            d.height      = (NSUInteger)((std::max(br.h, 1) + 63) & ~63);
                            d.storageMode = MTLStorageModePrivate;
                            d.usage       = MTLTextureUsageShaderRead;
                            c.backdrop    = [c.dev newTextureWithDescriptor:d];
                        }
                        if (c.backdrop)
                        {
                            end_pass(rec);
                            id<MTLBlitCommandEncoder> bl = [c.cb blitCommandEncoder];
                            [bl copyFromTexture:cur
                                    sourceSlice:0
                                    sourceLevel:0
                                   sourceOrigin:MTLOriginMake((NSUInteger)br.x, (NSUInteger)br.y, 0)
                                     sourceSize:MTLSizeMake((NSUInteger)br.w, (NSUInteger)br.h, 1)
                                      toTexture:c.backdrop
                               destinationSlice:0
                               destinationLevel:0
                              destinationOrigin:MTLOriginMake(0, 0, 0)];
                            [bl endEncoding];
                            reopen_pass(rec, cur);
                            if (!rec.enc)
                                continue;
                            // What the pass set up at its start, again on the new encoder.
                            [rec.enc setVertexBuffer:vbuf offset:voff atIndex:0];
                            [rec.enc setVertexBytes:proj length:kVertBytes atIndex:1];
                            [rec.enc setScissorRect:sc];
                            bound_premul  = -1;
                            bound_sampler = Sampler::Linear;

                            VariantParams bvp;
                            backdrop_params(cmd.blend, corner(q), corner(q + 1), corner(q + 3), br,
                                            (int)c.backdrop.width, (int)c.backdrop.height, false, bvp);
                            const FragBlock fb_ = frag_block(nullptr, 0, 0, 0, 0, true, &bvp);
                            use_pipe(rec, bpipe->blend_off);
                            [rec.enc setFragmentBytes:fb_.d length:kFragBytes atIndex:0];
                            [rec.enc setFragmentTexture:tx->tex atIndex:0];
                            [rec.enc setFragmentTexture:c.backdrop atIndex:3];
                            [rec.enc setFragmentSamplerState:c.sampler atIndex:3];
                            [rec.enc drawIndexedPrimitives:MTLPrimitiveTypeTriangle
                                                indexCount:cmd.elem_count
                                                 indexType:MTLIndexTypeUInt32
                                               indexBuffer:ibuf
                                         indexBufferOffset:ioff + (size_t)cmd.idx_offset * sizeof(DrawIdx)];
                            use_pipe(rec, main->blend_on);
                            continue;
                        }
                    }
                }

                // A shader variant: its own pipeline and block for this one command.
                Pipe* vpipe = cmd.variant != Variant::None ? variant_pipe(cmd.variant) : nullptr;
                if (vpipe)
                {
                    const VariantParams* vparams =
                        cmd.vparams >= 0 && (size_t)cmd.vparams < dl.variant_params().size()
                            ? &dl.variant_params()[(size_t)cmd.vparams] : nullptr;
                    const FragBlock fv = frag_block(nullptr, 0, 0, 0, 0, premul, vparams);
                    use_pipe(rec, pipe_for(*vpipe, cmd.blend));
                    [rec.enc setFragmentBytes:fv.d length:kFragBytes atIndex:0];
                    bound_premul = -1;   // the next ordinary command sets its block again
                    [rec.enc setFragmentTexture:tx->tex atIndex:0];
                    // Its second texture: the layer tagged tex1, [[texture(3)]]; white where none.
                    if (cmd.tex1)
                    {
                        id<MTLTexture> t1 = c.white.tex;
                        const int      sp = dl.pass_of(cmd.tex1);
                        if (sp > 0 && (size_t)sp < made.size() && made[(size_t)sp] >= 0)
                            t1 = c.targets[(size_t)made[(size_t)sp]].t.tex;
                        [rec.enc setFragmentTexture:t1 atIndex:3];
                        [rec.enc setFragmentSamplerState:c.sampler atIndex:3];
                    }
                    [rec.enc drawIndexedPrimitives:MTLPrimitiveTypeTriangle
                                        indexCount:cmd.elem_count
                                         indexType:MTLIndexTypeUInt32
                                       indexBuffer:ibuf
                                 indexBufferOffset:ioff + (size_t)cmd.idx_offset * sizeof(DrawIdx)];
                    use_pipe(rec, main->blend_on);
                    continue;
                }
                if (bound_premul != (int)premul)
                {
                    [rec.enc setFragmentBytes:(premul ? f1.d : f0.d) length:kFragBytes atIndex:0];
                    bound_premul = (int)premul;
                }
                [rec.enc setFragmentTexture:tx->tex atIndex:0];
                // In a pass with a stencil, the main program through the
                // pipelines made for one, and the command's stencil state:
                // what the fill's three steps (dil_path_stencil.cpp) are drawn with.
                if (stencil_ok)
                {
                    const bool counting =
                        cmd.stencil == StencilMode::FillNonZero || cmd.stencil == StencilMode::FillEvenOdd;
                    id<MTLRenderPipelineState> sp = stencil_pipe(counting, main->frag);
                    id<MTLDepthStencilState>   ss = stencil_state(cmd.stencil);
                    if (!sp || !ss)
                        continue;
                    use_pipe(rec, sp);
                    [rec.enc setDepthStencilState:ss];
                    [rec.enc setStencilReferenceValue:0];
                    [rec.enc drawIndexedPrimitives:MTLPrimitiveTypeTriangle
                                        indexCount:cmd.elem_count
                                         indexType:MTLIndexTypeUInt32
                                       indexBuffer:ibuf
                                 indexBufferOffset:ioff + (size_t)cmd.idx_offset * sizeof(DrawIdx)];
                    continue;
                }
                // layer.blendMode: a pipeline with that blend state for this one command.
                const bool blended = cmd.blend != BlendMode::Normal && !blend_needs_shader(cmd.blend);
                if (blended)
                    use_pipe(rec, pipe_for(*main, cmd.blend));
                [rec.enc drawIndexedPrimitives:MTLPrimitiveTypeTriangle
                                    indexCount:cmd.elem_count
                                     indexType:MTLIndexTypeUInt32
                                   indexBuffer:ibuf
                             indexBufferOffset:ioff + (size_t)cmd.idx_offset * sizeof(DrawIdx)];
                if (blended)
                    use_pipe(rec, main->blend_on);
            }
            end_pass(rec);
        }

        // The effects on the layers just finished, before the level above draws them back.
        if (level == 0)
            continue;
        // Each layer's own command drawing it back (back_by), not every
        // command at every level: a ShaderEffectSource's layer is 1000 levels
        // deep (begin_layer), and each of those levels walked the whole list.
        for (size_t lp = 1; lp < passes.size(); ++lp)
        {
            if (passes[lp].depth != level || back_by[lp] < 0)
                continue;
            const DrawCmd& cmd = dl.commands()[(size_t)back_by[lp]];
            if (cmd.tex_pass < 0 || !cmd.effect.any())
                continue;
            if ((size_t)cmd.tex_pass >= passes.size() || passes[(size_t)cmd.tex_pass].depth != level)
                continue;
            if (hit[(size_t)cmd.tex_pass])
                continue;
            const int si = made[(size_t)cmd.tex_pass];
            if (si < 0)
                continue;

            const EffectParams& fx = cmd.effect;
            Pipe* pr = fx.kind == EffectKind::Custom ? custom_pipe(dl.shader(fx.program)) : effect_pipe(fx.kind);
            if (!pr)
                continue;
            const int tw = c.targets[(size_t)si].t.w, th = c.targets[(size_t)si].t.h;

            // One pass of an effect into `ti`: clear, then draw the quad with `pipe` reading `src`. Leaves the
            // pass open (the shadow draws the layer over it); the caller ends it. False when no encoder was made.
            const CustomEffect*     extra_textures = nullptr;   // a ShaderEffect's own, for into()
            id<MTLRenderPipelineState> vs_state   = nil;       // its vertex stage's pipeline (C6), for into()
            const std::vector<int>* extra_made     = nullptr;
            const DrawList*         extra_dl       = nullptr;
            auto into = [&](int ti, id<MTLRenderPipelineState> pipe, id<MTLTexture> src, const FragBlock& fb) {
                const int w = c.targets[(size_t)ti].t.w, h = c.targets[(size_t)ti].t.h;
                float m[16];
                ortho(0.0f, 0.0f, (float)w, (float)h, m);
                begin_pass(rec, c.targets[(size_t)ti].t.tex, transparent);
                if (!rec.enc)
                    return false;
                use_pipe(rec, pipe);
                [rec.enc setVertexBytes:m length:kVertBytes atIndex:1];
                [rec.enc setFragmentBytes:fb.d length:kFragBytes atIndex:0];
                [rec.enc setFragmentTexture:src atIndex:0];
                if (extra_textures)
                    for (int k = 0; k < 3; ++k)
                    {
                        id<MTLTexture> t = c.white.tex;
                        if (const Tex* tt = extra_textures->tex[k] ? tex_of(extra_textures->tex[k]) : nullptr)
                            t = tt->tex;
                        else if (extra_textures->key[k])
                        {
                            const int sp = extra_dl->pass_of(extra_textures->key[k]);
                            if (sp > 0 && (size_t)sp < extra_made->size() && (*extra_made)[(size_t)sp] >= 0)
                                t = c.targets[(size_t)(*extra_made)[(size_t)sp]].t.tex;
                        }
                        [rec.enc setFragmentTexture:t atIndex:(NSUInteger)(3 + k)];
                        [rec.enc setFragmentSamplerState:c.sampler atIndex:(NSUInteger)(3 + k)];
                    }
                if (vs_state && extra_textures)
                {
                    // The vertex block, { float4x4 dil_Matrix; float4 dil_u0..3; float dil_Opacity; } (144
                    // bytes) at [[buffer(1)]], and the mesh at [[buffer(0)]].
                    uint8_t vb[144] = {};
                    scale_columns_dp(m, extra_textures->dp);
                    memcpy(vb, m, 64);
                    memcpy(vb + 64, extra_textures->u, 64);
                    const float one = 1.0f;
                    memcpy(vb + 128, &one, 4);
                    [rec.enc setVertexBytes:vb length:sizeof vb atIndex:1];
                    std::vector<float> mesh;
                    effect_mesh(*extra_textures, w, h, mesh);
                    std::vector<DrawVert> dv(mesh.size() / 4);
                    for (size_t q = 0; q < dv.size(); ++q)
                    {
                        dv[q].pos = Vec2(mesh[q * 4], mesh[q * 4 + 1]);
                        dv[q].uv  = Vec2(mesh[q * 4 + 2], mesh[q * 4 + 3]);
                        dv[q].col = 0xFFFFFFFFu;
                    }
                    id<MTLBuffer> mb = [c.dev newBufferWithBytes:dv.data()
                                                          length:dv.size() * sizeof(DrawVert)
                                                         options:MTLResourceStorageModeShared];
                    [rec.enc setVertexBuffer:mb offset:0 atIndex:0];
                    [rec.enc drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:dv.size()];
                    return true;
                }
                draw_fx_quad(rec, w, h);
                return true;
            };

            int result = -1;
            if (fx.kind == EffectKind::Blur || fx.kind == EffectKind::Shadow)
            {
                Pipe* blur = effect_pipe(EffectKind::Blur);
                if (!blur)
                    continue;
                // Wider still: on a copy halved and halved
                // again until the blur fits its taps; see dil_gl.cpp.
                int want = fx.radius >= 8.0f ? 2 : 1;   // under it, a half-size copy is levels off
                while (want < 16 && fx.radius * kBlurReach / (float)want > 24.0f)
                    want *= 2;
                int src = si, sw = tw, sh = th, got = 1;
                while (got * 2 < want)
                {
                    const int dw = (sw + 1) / 2, dh = (sh + 1) / 2;
                    const int d  = take_target(dw, dh);
                    if (d < 0)
                        break;
                    EffectParams copy;
                    copy.kind = EffectKind::Blur;
                    if (!into(d, blur->blend_off, c.targets[(size_t)src].t.tex, frag_block(&copy, dw, dh, 0.0f, 0.0f, false)))
                        break;
                    end_pass(rec);
                    src = d;
                    sw  = dw;
                    sh  = dh;
                    got *= 2;
                }
                const bool  half = want > 1;
                const int   bw   = half ? (sw + 1) / 2 : sw;
                const int   bh   = half ? (sh + 1) / 2 : sh;
                const float k    = (float)(half ? got * 2 : 1);
                const int across = take_target(bw, bh);
                const int down   = across >= 0 ? take_target(bw, bh) : -1;
                if (down < 0)
                    continue;
                EffectParams b1 = fx;
                b1.kind   = EffectKind::Blur;
                b1.radius = fx.radius / k;

                bool drew = into(across, blur->blend_off, c.targets[(size_t)src].t.tex,
                                 frag_block(&b1, bw, bh, (half ? 2.0f : 1.0f) / (float)sw, 0.0f, false));
                end_pass(rec);
                drew = into(down, blur->blend_off, c.targets[(size_t)across].t.tex,
                            frag_block(&b1, bw, bh, 0.0f, 1.0f / (float)bh, false)) && drew;
                end_pass(rec);

                if (fx.kind == EffectKind::Blur)
                {
                    // No encoder (the device going away mid-frame): the target
                    // holds garbage, so the layer shows unblurred instead.
                    result = drew ? down : si;
                }
                else
                {
                    const int out = take_target(tw, th);
                    if (out < 0)
                        continue;
                    // The shadow from the blurred alpha, then the layer itself over it (premultiplied onto premultiplied).
                    drew = into(out, pr->blend_off, c.targets[(size_t)down].t.tex,
                                frag_block(&fx, tw, th, 0.0f, 0.0f, false)) && drew;
                    if (drew)
                    {
                        Pipe* main = effect_pipe(EffectKind::None);
                        if (main)
                        {
                            float m[16];
                            ortho(0.0f, 0.0f, (float)tw, (float)th, m);
                            use_pipe(rec, main->blend_on);
                            const FragBlock over = frag_block(nullptr, 0, 0, 0, 0, true);
                            [rec.enc setVertexBytes:m length:kVertBytes atIndex:1];
                            [rec.enc setFragmentBytes:over.d length:kFragBytes atIndex:0];
                            [rec.enc setFragmentTexture:c.targets[(size_t)si].t.tex atIndex:0];
                            draw_fx_quad(rec, tw, th);
                        }
                    }
                    end_pass(rec);
                    result = drew ? out : si;
                }
            }
            else
            {
                const int out = take_target(tw, th);
                if (out < 0)
                    continue;
                const CustomEffect* ce = fx.kind == EffectKind::Custom && fx.custom >= 0 &&
                                                 (size_t)fx.custom < dl.customs().size()
                                             ? &dl.customs()[(size_t)fx.custom] : nullptr;
                const FragBlock fb = fx.kind == EffectKind::Custom ? custom_block(ce) : frag_block(&fx, tw, th, 0.0f, 0.0f, false);
                // A vertex stage over a mesh: its pipeline, from its MSL (entry
                // dil_EffectVert) with the fragment's function.
                vs_state = nil;
                // Both texts make the key: a ShaderEffect with a vertex stage and no fragment
                // text (the passthrough's `pr`) has no pipeline of its own -- and its null text
                // added to a std::string crashed here.
                if (ce && ce->vertex >= 0 && dl.shader(ce->vertex) && dl.shader(fx.program) && pr->frag)
                {
                    const std::string vkey = std::string(dl.shader(ce->vertex)) + '\x01' + dl.shader(fx.program);
                    for (const auto& p : c.vs_pipes)
                        if (p.first == vkey)
                            vs_state = p.second;
                    if (!vs_state)
                    {
                        for (const CustomShader& s : c.customs)
                            if (s.glsl == dl.shader(ce->vertex) && !s.msl.empty())
                                if (id<MTLFunction> vf = function(s.msl.c_str(), "dil_EffectVert"))
                                    vs_state = make_pipeline(pr->frag, false, BlendMode::Normal, vf);
                        c.vs_pipes.push_back({ vkey, vs_state });
                    }
                }
                // A ShaderEffect's own textures at [[texture(3..5)]], set before the
                // pass draws: into() opens a new encoder, so they are set through a hook it calls.
                extra_textures = ce;
                extra_made     = &made;
                extra_dl       = &dl;
                const bool drew = into(out, vs_state ? vs_state : pr->blend_off, c.targets[(size_t)si].t.tex, fb);
                extra_textures = nullptr;
                vs_state       = nil;
                end_pass(rec);
                result = drew ? out : si;
            }
            made[(size_t)cmd.tex_pass] = result;
            ++g_stats.effect_passes;
        }

        // layer.mipmap: the finished texture copied into one
        // with a mip chain, which is then made, before the level above draws
        // it back. A blit encoder of its own, between the render passes.
        for (size_t pi = 1; pi < passes.size(); ++pi)
        {
            if (passes[pi].depth != level || !passes[pi].mipmap || hit[pi] || made[pi] < 0)
                continue;
            const int src = made[pi];
            const int w   = c.targets[(size_t)src].t.w, h = c.targets[(size_t)src].t.h;
            const int dst = take_target(w, h, true);
            if (dst < 0)
                continue;
            if (rec.enc)
                end_pass(rec);
            id<MTLBlitCommandEncoder> bl = [c.cb blitCommandEncoder];
            if (!bl)
                continue;
            [bl copyFromTexture:c.targets[(size_t)src].t.tex
                    sourceSlice:0
                    sourceLevel:0
                   sourceOrigin:MTLOriginMake(0, 0, 0)
                     sourceSize:MTLSizeMake((NSUInteger)w, (NSUInteger)h, 1)
                      toTexture:c.targets[(size_t)dst].t.tex
               destinationSlice:0
               destinationLevel:0
              destinationOrigin:MTLOriginMake(0, 0, 0)];
            [bl generateMipmapsForTexture:c.targets[(size_t)dst].t.tex];
            [bl endEncoding];
            made[pi] = dst;
        }
    }

    for (size_t pi = 1; pi < passes.size(); ++pi)
    {
        if (hit[pi] || made[pi] < 0)
            continue;
        c.cache[pi].key    = key[pi];
        c.cache[pi].target = made[pi];
        c.targets[(size_t)made[pi]].held = true;
    }
    trim_targets();
}

// A pass that only clears `tex`: a frame with nothing drawn is still its clear colour.
void clear_pass(id<MTLTexture> tex, const float clear[4])
{
    Recorder rec;
    begin_pass(rec, tex, clear);
    end_pass(rec);
}

// The frame's drawable had no pass yet (render() was not called, or drew no screen pass): clear it.
void ensure_screen()
{
    Ctx& c = M();
    if (!c.screen_done && c.drawable)
    {
        clear_pass(c.drawable.texture, c.clear);
        c.screen_done = true;
    }
}

// Drops an open frame without committing it: its drawable goes back to the layer unpresented.
void abandon_frame()
{
    Ctx& c = M();
    c.cb         = nil;
    c.drawable   = nil;
    c.frame_open = false;
    c.submitted  = false;
}

bool device_gone() { return g_device_gone.load(); }

// Tests: what a device removal does to the app. The device is in fact fine: let what it runs finish first.
void simulated_loss()
{
    Ctx& c = M();
    c.loss_requested = false;
    ::dil::log_info("dil", "metal: simulating a lost device");
    abandon_frame();
    wait_idle();
    lost();
}

// The converted pixels of a read-back: BGRA bytes into RGB (top row first) or straight RGBA.
void unpack_px(const uint8_t* src, int n, uint8_t* out, bool rgb, bool unpremultiply)
{
    for (int i = 0; i < n; ++i)
    {
        uint8_t r = src[i * 4 + 2], g = src[i * 4 + 1], b = src[i * 4], a = src[i * 4 + 3];
        if (unpremultiply)
        {
            if (a == 0)
                r = g = b = 0;
            else
            {
                const int rr = (r * 255 + a / 2) / a, gg = (g * 255 + a / 2) / a, bb = (b * 255 + a / 2) / a;
                r = (uint8_t)(rr > 255 ? 255 : rr);
                g = (uint8_t)(gg > 255 ? 255 : gg);
                b = (uint8_t)(bb > 255 ? 255 : bb);
            }
        }
        if (rgb)
        {
            out[i * 3] = r; out[i * 3 + 1] = g; out[i * 3 + 2] = b;
        }
        else
        {
            out[i * 4] = r; out[i * 4 + 1] = g; out[i * 4 + 2] = b; out[i * 4 + 3] = a;
        }
    }
}

// A blit of a w x h rectangle of `tex` at (x, y) into a new shared buffer, in the current command buffer.
id<MTLBuffer> blit_out(id<MTLTexture> tex, int x, int y, int w, int h)
{
    Ctx& c = M();
    const size_t  row = (size_t)w * 4;
    id<MTLBuffer> out = [c.dev newBufferWithLength:row * (size_t)h options:MTLResourceStorageModeShared];
    id<MTLBlitCommandEncoder> blit = out ? [c.cb blitCommandEncoder] : nil;
    if (!blit)
        return nil;
    [blit copyFromTexture:tex
                     sourceSlice:0
                     sourceLevel:0
                    sourceOrigin:MTLOriginMake((NSUInteger)x, (NSUInteger)y, 0)
                      sourceSize:MTLSizeMake((NSUInteger)w, (NSUInteger)h, 1)
                        toBuffer:out
               destinationOffset:0
          destinationBytesPerRow:row
        destinationBytesPerImage:row * (size_t)h];
    [blit endEncoding];
    return out;
}

} // namespace

bool frame_begin(int w, int h, float r, float g, float b, float a)
{
    Ctx& c = M();
    (void)w;
    (void)h;
    @autoreleasepool
    {
        if (c.frame_open)
            abandon_frame();   // the host never ended the last one
        if (!c.ready && !init())
            return false;
        if (c.loss_requested)
        {
            simulated_loss();
            return false;   // the next call builds it all again
        }
        if (device_gone())
        {
            ::dil::log_error("dil", "metal: the device went away");
            lost();
            return false;
        }
        CAMetalLayer* layer = layer_of(c.win);
        if (!layer)
            return false;   // not a windowed Metal: the host should not have asked
        // Every layer draws with the one device and the one colour format the pipelines were made for. The layer's
        // drawableSize is the host's (set outside frames): the frame is drawn at whatever size the drawable has.
        if (layer.device != c.dev)
            layer.device = c.dev;
        if (layer.pixelFormat != kColor)
            layer.pixelFormat = kColor;
        // P14: the retained frame is blitted into the drawable, which a framebufferOnly one refuses.
        if (c.retain_on && layer.framebufferOnly)
            layer.framebufferOnly = NO;
        const CGSize ds = layer.drawableSize;
        if (ds.width < 1.0 || ds.height < 1.0)
            return false;
        if (!begin_recording())
            return false;
        c.drawable = [layer nextDrawable];   // nil after a second with none free, or for a layer being torn down
        if (!c.drawable)
        {
            c.cb = nil;
            return false;
        }
        c.clear[0] = r; c.clear[1] = g; c.clear[2] = b; c.clear[3] = a;
        c.frame_open  = true;
        c.submitted   = false;
        c.screen_done = false;
    }
    return true;
}

void render(const DrawList& dl, int fb_w, int fb_h)
{
    run_before_render();   // the atlas's pending rows (font::flush_uploads)
    Ctx& c = M();
    if (!c.ready || fb_w <= 0 || fb_h <= 0 || !c.frame_open || c.submitted)
        return;
    @autoreleasepool
    {
        id<MTLTexture> tex = c.drawable.texture;
        // P14: through the retained texture, the damage only when it holds last frame.
        if (c.retain_on && !tex.framebufferOnly)
        {
            const int w = (int)tex.width, h = (int)tex.height;
            if (!c.retain || (int)c.retain.width != w || (int)c.retain.height != h)
            {
                MTLTextureDescriptor* d = [[MTLTextureDescriptor alloc] init];
                d.textureType = MTLTextureType2D;
                d.pixelFormat = kColor;
                d.width       = (NSUInteger)w;
                d.height      = (NSUInteger)h;
                d.storageMode = MTLStorageModePrivate;
                d.usage       = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead;
                c.retain       = [c.dev newTextureWithDescriptor:d];
                c.retain_valid = false;
            }
            if (c.retain)
            {
                const DrawShared& sh = draw_shared();
                Screen s;
                s.tex = c.retain;
                s.w   = w;
                s.h   = h;
                memcpy(s.clear, c.clear, sizeof s.clear);
                s.partial = sh.partial && c.retain_valid;
                if (s.partial)
                {
                    const int x0 = std::max(0, (int)floorf(sh.damage.x0)), y0 = std::max(0, (int)floorf(sh.damage.y0));
                    const int x1 = std::min(w, (int)ceilf(sh.damage.x1)), y1 = std::min(h, (int)ceilf(sh.damage.y1));
                    s.damage = { (NSUInteger)x0, (NSUInteger)y0, (NSUInteger)std::max(0, x1 - x0),
                                 (NSUInteger)std::max(0, y1 - y0) };
                }
                bool done = false;
                if (dl.indices().empty())
                {
                    if (!s.partial)
                        clear_pass(c.retain, c.clear);
                    else
                    {
                        // Nothing drawn is still a frame: what was in the damage has gone.
                        Recorder rec;
                        reopen_pass(rec, c.retain);
                        if (rec.enc)
                        {
                            float proj[16];
                            ortho(0.0f, 0.0f, (float)w, (float)h, proj);
                            [rec.enc setVertexBytes:proj length:kVertBytes atIndex:1];
                            clear_damage(rec, s);
                        }
                        end_pass(rec);
                    }
                }
                else
                    draw_list(dl, s, done);
                id<MTLBlitCommandEncoder> bl = [c.cb blitCommandEncoder];
                [bl copyFromTexture:c.retain
                        sourceSlice:0
                        sourceLevel:0
                       sourceOrigin:MTLOriginMake(0, 0, 0)
                         sourceSize:MTLSizeMake((NSUInteger)w, (NSUInteger)h, 1)
                          toTexture:tex
                   destinationSlice:0
                   destinationLevel:0
                  destinationOrigin:MTLOriginMake(0, 0, 0)];
                [bl endEncoding];
                c.retain_valid = true;
                c.screen_done  = true;
                return;
            }
        }
        if (dl.indices().empty())
        {
            // Nothing to draw: still clear the image, which is what the frame is.
            clear_pass(tex, c.clear);
            c.screen_done = true;
            return;
        }
        Screen s;
        s.tex = tex;
        s.w   = (int)tex.width;
        s.h   = (int)tex.height;
        memcpy(s.clear, c.clear, sizeof s.clear);
        draw_list(dl, s, c.screen_done);
    }
}

// P14: see dil_gpu.h.
void set_retained(bool on)
{
    Ctx& c = M();
    c.retain_on = on;
    if (!on)
    {
        c.retain       = nil;
        c.retain_valid = false;
    }
}

int retained_age()
{
    const Ctx& c = M();
    return c.retain_on && c.retain_valid ? 1 : 0;
}

bool frame_end()
{
    Ctx& c = M();
    if (!c.ready || !c.frame_open)
        return false;
    @autoreleasepool
    {
        if (c.loss_requested)
        {
            simulated_loss();
            return false;
        }
        if (!c.submitted)
        {
            ensure_screen();
            if (c.drawable.layer.presentsWithTransaction)
            {
                // A live resize: shown by the Core Animation transaction that resizes the window, which
                // wants it presented here, once its commands are scheduled.
                id<MTLCommandBuffer> cb = c.cb;
                commit_recording();
                [cb waitUntilScheduled];
                [c.drawable present];
            }
            else
            {
                [c.cb presentDrawable:c.drawable];
                commit_recording();
            }
        }
        else
            [c.drawable present];   // frame_read_rgb() committed it and waited: it is drawn
        c.drawable   = nil;
        c.frame_open = false;
        c.submitted  = false;
        if (device_gone())
        {
            lost();
            return false;
        }
    }
    return true;
}

// The finished frame, read back before it is presented: the copy is recorded after the draw, the frame is committed
// and waited for, and frame_end() then only presents. Needs the layer's framebufferOnly = NO.
bool frame_read_rgb(int fb_h, int x, int y, int w, int h, std::vector<uint8_t>& rgb)
{
    Ctx& c = M();
    (void)fb_h;
    if (!c.ready || !c.frame_open || c.submitted || w <= 0 || h <= 0)
        return false;
    @autoreleasepool
    {
        id<MTLTexture> tex = c.drawable.texture;
        const int sw = (int)tex.width, sh = (int)tex.height;
        if (x < 0 || y < 0 || x + w > sw || y + h > sh)
            return false;
        if (tex.framebufferOnly)
        {
            complain("frame_read_rgb", "the layer's drawables are framebufferOnly");
            return false;
        }
        ensure_screen();
        id<MTLBuffer> out = blit_out(tex, x, y, w, h);
        if (!out)
            return false;
        id<MTLCommandBuffer> cb = c.cb;
        commit_recording();
        c.submitted = true;
        [cb waitUntilCompleted];
        if (cb.status != MTLCommandBufferStatusCompleted)
            return false;
        rgb.resize((size_t)w * h * 3);
        unpack_px((const uint8_t*)out.contents, w * h, rgb.data(), true, false);
    }
    return true;
}

bool render_to_rgba(const DrawList& dl, int w, int h, std::vector<uint8_t>& rgba)
{
    run_before_render();   // the atlas's pending rows (font::flush_uploads)
    Ctx& c = M();
    rgba.clear();
    if (!c.ready || w <= 0 || h <= 0 || w > kMaxTexture || h > kMaxTexture)
        return false;
    if (c.frame_open)
        return false;   // a windowed frame is being recorded: not now
    bool good = false;
    @autoreleasepool
    {
        // A texture of its own, drawn as the "screen" and copied to a buffer.
        Tex t;
        if (!make_texture(t, w, h, Format::RGBA8, true) || !begin_recording())
            return false;
        Screen s;
        s.tex = t.tex;
        s.w   = w;
        s.h   = h;
        bool drawn = false;
        if (!dl.indices().empty())
            draw_list(dl, s, drawn);
        if (!drawn)
            clear_pass(t.tex, s.clear);
        id<MTLBuffer>        out = blit_out(t.tex, 0, 0, w, h);
        id<MTLCommandBuffer> cb  = c.cb;
        if (!out)
        {
            c.cb = nil;
            return false;
        }
        commit_recording();
        [cb waitUntilCompleted];
        good = cb.status == MTLCommandBufferStatusCompleted;
        if (good)
        {
            rgba.resize((size_t)w * h * 4);
            unpack_px((const uint8_t*)out.contents, w * h, rgba.data(), false, true);
        }
    }
    if (device_gone())
        lost();
    return good;
}

//-----------------------------------------------------------------------------
// For dil::video (D92 stage 4): a texture drawn into from outside, the device,
// and a command buffer that runs before the frame's.
//-----------------------------------------------------------------------------

TextureId create_target_texture(int w, int h)
{
    Ctx& c = M();
    if (!c.ready || w <= 0 || h <= 0 || w > kMaxTexture || h > kMaxTexture)
        return 0;
    Tex t;
    @autoreleasepool
    {
        if (!make_texture(t, w, h, Format::RGBA8, true))
            return 0;
    }
    t.used = true;
    uint32_t id;
    if (!c.free_ids.empty())
    {
        id = c.free_ids.back();
        c.free_ids.pop_back();
        c.texs[id - 1] = t;
    }
    else
    {
        c.texs.push_back(t);
        id = (uint32_t)c.texs.size();
    }
    return (TextureId)id;
}

void* native_device()
{
    Ctx& c = M();
    return c.ready ? (__bridge void*)c.dev : nullptr;
}

void* native_texture(TextureId tex)
{
    note_texture(tex);   // asked for to be drawn into: a layer that drew it is stale (B2)
    Tex* t = tex_of(tex);
    return M().ready && t ? (__bridge void*)t->tex : nullptr;
}

void* command_buffer_before_frame()
{
    Ctx& c = M();
    if (!c.ready)
        return nullptr;
    flush_uploads();   // the uploads first, as the frame would have them
    id<MTLCommandBuffer> cb = new_command_buffer();
    return cb ? (__bridge_retained void*)cb : nullptr;
}

} // namespace metal
} // namespace gpu
} // namespace dil

#endif // DIL_HAVE_METAL
