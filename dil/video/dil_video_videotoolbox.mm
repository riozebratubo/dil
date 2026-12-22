// dil::video's hardware route on the Mac (D92 stage 4): VideoToolbox decoding,
// each frame a CVPixelBuffer whose planes become Metal textures through a
// CVMetalTextureCache (no copy), drawn into the element's texture on the
// renderer's own queue by a small shader that also does the colour conversion,
// the rotation and, for HDR, the tone mapping -- dil_video_vaapi.cpp's, in Metal's
// language. Metal only: under OpenGL there is no device here and videos decode on
// the CPU. Any step that fails makes the Player fall back to the CPU.
//
// rdil: rdil-video's gpu_videotoolbox.rs.

#include "dil/video/dil_video_player.h"

#include "dil/render/dil_gpu.h"
#include "dil/runtime/dil_log.h"

#import <CoreVideo/CoreVideo.h>
#import <Metal/Metal.h>

namespace dil {
namespace video {

namespace {

AVBufferRef* g_device_ref = nullptr;
bool         g_tried      = false;

// The shader's constants: the same in Metal's struct below.
struct Params
{
    float turn[4];   // from the target's position to the frame's, column by column
    int   space;     // 0 BT.601, 1 BT.709, 2 BT.2020
    int   full;
    int   transfer;  // 0 SDR, 1 PQ, 2 HLG
    int   pad;
};

const char kShader[] = R"(
#include <metal_stdlib>
using namespace metal;
struct Params { float2x2 turn; int space; int full; int transfer; int pad; };
struct VOut { float4 pos [[position]]; float2 uv; };
vertex VOut dil_video_v(uint vid [[vertex_id]], constant Params& p [[buffer(0)]])
{
    float2 q = float2(float((vid & 1) * 2) - 1.0, float(vid & 2) - 1.0);
    VOut o;
    o.uv  = (p.turn * q) * 0.5 + 0.5;
    o.pos = float4(q.x, -q.y, 0.0, 1.0);   // row 0 of the target is row 0 of the frame, as in GL's
    return o;
}
float3 pq(float3 e)
{
    const float m1 = 0.1593017578125, m2 = 78.84375, c1 = 0.8359375, c2 = 18.8515625, c3 = 18.6875;
    float3 p = pow(max(e, float3(0.0)), float3(1.0 / m2));
    return pow(max(p - c1, float3(0.0)) / (c2 - c3 * p), float3(1.0 / m1)) * 10000.0 / 203.0;
}
float3 hlg(float3 e)
{
    const float a = 0.17883277, b = 0.28466892, c = 0.55991073;
    float3 s = mix(e * e / 3.0, (exp((e - c) / a) + b) / 12.0, step(0.5, e));
    return pow(s, float3(1.2)) * 1000.0 / 203.0;
}
float3 tone(float3 c)
{
    const float peak = 1000.0 / 203.0;
    c = max(float3x3(float3(1.6605, -0.1246, -0.0182), float3(-0.5876, 1.1329, -0.1006), float3(-0.0728, -0.0083, 1.1187)) * c, float3(0.0));
    c = c * (1.0 + c / (peak * peak)) / (1.0 + c);
    return mix(12.92 * c, 1.055 * pow(c, float3(1.0 / 2.4)) - 0.055, step(0.0031308, c));
}
fragment float4 dil_video_f(VOut in [[stage_in]], texture2d<float> ty [[texture(0)]], texture2d<float> tuv [[texture(1)]],
                            sampler s [[sampler(0)]], constant Params& p [[buffer(0)]])
{
    float y = ty.sample(s, in.uv).r;
    float2 uv = tuv.sample(s, in.uv).rg - float2(0.5);
    if (p.full == 0) { y = (y - 16.0 / 255.0) * 255.0 / 219.0; uv *= 255.0 / 224.0; }
    float kr = p.space == 0 ? 0.299 : p.space == 1 ? 0.2126 : 0.2627;
    float kb = p.space == 0 ? 0.114 : p.space == 1 ? 0.0722 : 0.0593;
    float kg = 1.0 - kr - kb;
    float3 rgb = float3(y + (2.0 - 2.0 * kr) * uv.y,
                        y - (kb * (2.0 - 2.0 * kb) * uv.x + kr * (2.0 - 2.0 * kr) * uv.y) / kg,
                        y + (2.0 - 2.0 * kb) * uv.x);
    if (p.transfer == 1) rgb = tone(pq(rgb));
    else if (p.transfer == 2) rgb = tone(hlg(rgb));
    return float4(clamp(rgb, 0.0, 1.0), 1.0);
}
)";

struct Blit
{
    id<MTLDevice>              dev      = nil;
    id<MTLRenderPipelineState> pipe     = nil;
    MTLPixelFormat             pipe_fmt = MTLPixelFormatInvalid;
    id<MTLFunction>            vert = nil, frag = nil;
    id<MTLSamplerState>        sampler  = nil;
    CVMetalTextureCacheRef     cache    = nullptr;
    bool                       failed   = false;

    ~Blit()
    {
        if (cache)
            CFRelease(cache);
    }
};

bool make(Blit& b, id<MTLDevice> dev)
{
    b.dev = dev;
    NSError*       err = nil;
    id<MTLLibrary> lib = [dev newLibraryWithSource:@(kShader) options:nil error:&err];
    if (!lib)
    {
        ::dil::log_error("video", "the VideoToolbox shader did not compile: %s",
                         err ? err.localizedDescription.UTF8String : "");
        return false;
    }
    b.vert = [lib newFunctionWithName:@"dil_video_v"];
    b.frag = [lib newFunctionWithName:@"dil_video_f"];
    MTLSamplerDescriptor* s = [[MTLSamplerDescriptor alloc] init];
    s.minFilter    = MTLSamplerMinMagFilterLinear;
    s.magFilter    = MTLSamplerMinMagFilterLinear;
    s.sAddressMode = MTLSamplerAddressModeClampToEdge;
    s.tAddressMode = MTLSamplerAddressModeClampToEdge;
    b.sampler      = [dev newSamplerStateWithDescriptor:s];
    return b.vert && b.frag && b.sampler &&
           CVMetalTextureCacheCreate(kCFAllocatorDefault, nullptr, dev, nullptr, &b.cache) == kCVReturnSuccess;
}

bool pipeline_for(Blit& b, MTLPixelFormat fmt)
{
    if (b.pipe && b.pipe_fmt == fmt)
        return true;
    MTLRenderPipelineDescriptor* d = [[MTLRenderPipelineDescriptor alloc] init];
    d.vertexFunction                  = b.vert;
    d.fragmentFunction                = b.frag;
    d.colorAttachments[0].pixelFormat = fmt;
    NSError* err = nil;
    b.pipe       = [b.dev newRenderPipelineStateWithDescriptor:d error:&err];
    b.pipe_fmt   = fmt;
    if (!b.pipe)
        ::dil::log_error("video", "the VideoToolbox pipeline was refused: %s", err ? err.localizedDescription.UTF8String : "");
    return b.pipe != nil;
}

// A plane of the pixel buffer as a texture; the CVMetalTexture is the caller's to release.
CVMetalTextureRef plane(Blit& b, CVPixelBufferRef pb, size_t index, MTLPixelFormat fmt)
{
    CVMetalTextureRef t = nullptr;
    const size_t      w = CVPixelBufferGetWidthOfPlane(pb, index), h = CVPixelBufferGetHeightOfPlane(pb, index);
    if (CVMetalTextureCacheCreateTextureFromImage(kCFAllocatorDefault, b.cache, pb, nullptr, fmt, w, h, index, &t) !=
        kCVReturnSuccess)
        return nullptr;
    return t;
}

} // namespace

AVPixelFormat  hw_pixel_format() { return AV_PIX_FMT_VIDEOTOOLBOX; }
AVHWDeviceType hw_device_type() { return AV_HWDEVICE_TYPE_VIDEOTOOLBOX; }

AVBufferRef* hw_device_for_renderer()
{
    const Ff* f = ff();
    if (!f || gpu::selected() != gpu::Api::Metal)
        return nullptr;
    if (!g_tried)
    {
        g_tried = true;
        if (f->av_hwdevice_ctx_create(&g_device_ref, AV_HWDEVICE_TYPE_VIDEOTOOLBOX, nullptr, nullptr, 0) < 0)
        {
            g_device_ref = nullptr;
            ::dil::log_info("video", "no VideoToolbox: videos decode on the CPU");
        }
    }
    return g_device_ref ? f->av_buffer_ref(g_device_ref) : nullptr;
}

// The frame thread converts each frame (hw_blit()), on the renderer's queue.
bool hw_converts() { return false; }
AVBufferRef* hw_device_for_decoder() { return nullptr; }   // hw_device_for_renderer()'s is the one
bool hw_convert(void*&, const AVFrame*, int, int, int, Frame&) { return false; }
void hw_convert_free(void*& state) { state = nullptr; }
bool hw_present_shared(void*&, const Frame&, TextureId) { return false; }

const char* hw_decoder_name(AVCodecID) { return nullptr; }

bool hw_blit(void*& state, AVFrame* frame, AVBufferRef*, TextureId target, int w, int h, int rotation)
{
    @autoreleasepool
    {
        id<MTLDevice>  dev = (__bridge id<MTLDevice>)gpu::native_device();
        id<MTLTexture> out = (__bridge id<MTLTexture>)gpu::native_texture(target);
        CVPixelBufferRef pb = (CVPixelBufferRef)frame->data[3];
        if (!dev || !out || !pb)
            return false;
        Blit* b = (Blit*)state;
        if (!b || b->dev != dev)
        {
            delete b;
            b     = new Blit();
            state = b;
            if (!make(*b, dev))
                b->failed = true;
        }
        if (b->failed || !pipeline_for(*b, out.pixelFormat))
            return false;

        // NV12 and P010, video or full range: anything else goes through the CPU.
        const OSType fmt  = CVPixelBufferGetPixelFormatType(pb);
        const bool   ten  = fmt == kCVPixelFormatType_420YpCbCr10BiPlanarVideoRange ||
                         fmt == kCVPixelFormatType_420YpCbCr10BiPlanarFullRange;
        const bool   nv12 = fmt == kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange ||
                          fmt == kCVPixelFormatType_420YpCbCr8BiPlanarFullRange;
        if (!ten && !nv12)
            return false;
        CVMetalTextureRef y  = plane(*b, pb, 0, ten ? MTLPixelFormatR16Unorm : MTLPixelFormatR8Unorm);
        CVMetalTextureRef uv = plane(*b, pb, 1, ten ? MTLPixelFormatRG16Unorm : MTLPixelFormatRG8Unorm);
        id<MTLCommandBuffer> cb = (__bridge_transfer id<MTLCommandBuffer>)gpu::command_buffer_before_frame();
        if (!y || !uv || !cb)
        {
            if (y)
                CFRelease(y);
            if (uv)
                CFRelease(uv);
            return false;
        }

        Params p = { { 1, 0, 0, 1 }, 0, 0, 0, 0 };
        if (rotation == 90)       { p.turn[0] = 0;  p.turn[1] = -1; p.turn[2] = 1;  p.turn[3] = 0;  }
        else if (rotation == 180) { p.turn[0] = -1; p.turn[1] = 0;  p.turn[2] = 0;  p.turn[3] = -1; }
        else if (rotation == 270) { p.turn[0] = 0;  p.turn[1] = 1;  p.turn[2] = -1; p.turn[3] = 0;  }
        p.space = frame->colorspace == AVCOL_SPC_BT2020_NCL || frame->colorspace == AVCOL_SPC_BT2020_CL ? 2
                  : frame->colorspace == AVCOL_SPC_BT709                                                ? 1
                  : frame->colorspace == AVCOL_SPC_BT470BG || frame->colorspace == AVCOL_SPC_SMPTE170M  ? 0
                  : frame->height >= 720                                                                ? 1
                                                                                                        : 0;
        p.full     = frame->color_range == AVCOL_RANGE_JPEG || fmt == kCVPixelFormatType_420YpCbCr8BiPlanarFullRange ||
                     fmt == kCVPixelFormatType_420YpCbCr10BiPlanarFullRange
                         ? 1 : 0;
        p.transfer = frame->color_trc == AVCOL_TRC_SMPTE2084 ? 1 : frame->color_trc == AVCOL_TRC_ARIB_STD_B67 ? 2 : 0;

        MTLRenderPassDescriptor* pass = [MTLRenderPassDescriptor renderPassDescriptor];
        pass.colorAttachments[0].texture     = out;
        pass.colorAttachments[0].loadAction  = MTLLoadActionDontCare;
        pass.colorAttachments[0].storeAction = MTLStoreActionStore;
        id<MTLRenderCommandEncoder> e = [cb renderCommandEncoderWithDescriptor:pass];
        [e setViewport:(MTLViewport){ 0, 0, (double)w, (double)h, 0, 1 }];
        [e setRenderPipelineState:b->pipe];
        [e setVertexBytes:&p length:sizeof p atIndex:0];
        [e setFragmentBytes:&p length:sizeof p atIndex:0];
        [e setFragmentTexture:CVMetalTextureGetTexture(y) atIndex:0];
        [e setFragmentTexture:CVMetalTextureGetTexture(uv) atIndex:1];
        [e setFragmentSamplerState:b->sampler atIndex:0];
        [e drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4];
        [e endEncoding];
        // The planes and the frame's buffer stay until the GPU is done with them.
        CVPixelBufferRetain(pb);
        [cb addCompletedHandler:^(id<MTLCommandBuffer>) {
            CFRelease(y);
            CFRelease(uv);
            CVPixelBufferRelease(pb);
        }];
        [cb commit];
        CVMetalTextureCacheFlush(b->cache, 0);
        return true;
    }
}

void hw_blit_free(void*& state, bool)
{
    delete (Blit*)state;   // ARC lets go of the pipeline, the sampler and the device
    state = nullptr;
}

} // namespace video
} // namespace dil
