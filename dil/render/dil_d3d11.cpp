// DIL - the graphics backend on Direct3D 11. See dil_gpu.h.
//
// dil_gl.cpp's twin: the same draw list in, the same picture out, the same layer
// cache. What differs is the API's conventions, and they mostly go away:
//   * rows: D3D clip space has +y at the top of a target, and row 0 is the
//     top, so a layer's texture, the screen and v = 0 all agree without the
//     flip the GL side needs;
//   * the one-channel atlas is sampled as white with that alpha by the pixel
//     shader (a flag in the constant buffer) instead of a texture swizzle;
//   * the state a caller might have set is nobody's: DIL owns the context.
//
// The shaders are dil_d3d11.hlsl, compiled by fxc at build time into the
// headers included below.

#ifdef DIL_HAVE_D3D11

#include "dil/render/dil_d3d11.h"
#include "dil/render/dil_gpu.h"
#include "dil/runtime/dil.h"
#include "dil/runtime/dil_log.h"

#include <d3d11.h>
#include <d3d11_1.h>   // ID3D11DeviceContext1::ClearView (P14)
#include <dcomp.h>
#include <dxgi1_2.h>
#include <dxgi1_3.h>   // IDXGISwapChain2: the frame-latency waitable object
#include <wrl/client.h>

#include <math.h>
#include <stdio.h>
#include <string.h>

#include <atomic>
#include <string>
#include <utility>
#include <vector>

#ifdef _MSC_VER
#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "dxgi.lib")
#pragma comment(lib, "dcomp.lib")
#endif

// fxc's output, one array per entry point (dil/cmake/dil_windows.cmake).
#include "kVsMain.h"
#include "kPsMain.h"
#include "kPsBlur.h"
#include "kPsShadow.h"

using Microsoft::WRL::ComPtr;

namespace dil {
namespace gpu {
namespace d3d11 {

namespace {

void complain(const char* what, HRESULT hr)
{
    ::dil::log_error("dil", "Direct3D 11: %s failed (0x%08lx)", what, (unsigned long)hr);
}

// The constant buffer, mirrored from dil_d3d11.hlsl's `Frame`.
struct Consts
{
    float proj[4];
    float flags[4];
    float effect[4];
    float color[4];
    float offset[4];
    float u[16];   // a ShaderEffect's sixteen numbers
    float p[16];   // a shader variant's uP0..uP3
};

struct Texture
{
    ComPtr<ID3D11Texture2D>          tex;
    ComPtr<ID3D11ShaderResourceView> srv;
    Format                           fmt = Format::RGBA8;
    int                              w = 0, h = 0;
    // Asked for while the device was still being made on its thread
    // (start_device): its pixels kept here, the texture made from them once
    // there is a device (make_waiting) -- the app's first frame does not wait.
    bool                             waiting = false;
    std::vector<uint8_t>             pixels;
};

struct Target
{
    ComPtr<ID3D11Texture2D>          tex;
    ComPtr<ID3D11RenderTargetView>   rtv;
    ComPtr<ID3D11ShaderResourceView> srv;
    // A stencil, made the first time a pass drawn into it asks for one
    // (DrawPass::stencil: stencil-then-cover fills), and kept with it.
    ComPtr<ID3D11Texture2D>          ds;
    ComPtr<ID3D11DepthStencilView>   dsv;
    int  w = 0, h = 0;
    bool mips = false;   // a full mip chain (layer.mipmap)
    bool busy = false;
    bool held = false;
    int  idle = 0;
};

// What is kept of a layer between frames, matched by what drew it
// (dil_draw.h's match_layers(), P11).
using CachedLayer = CachedLayerSlot;

struct CustomShader
{
    std::string                  glsl;
    std::vector<unsigned char>   code;
    ComPtr<ID3D11PixelShader>    ps;
    ComPtr<ID3D11VertexShader>   vs;      // the same text as a vertex stage
    bool                         tried = false;
};

struct FxVert
{
    float    x, y, u, v;
    uint32_t col;
};

} // namespace

struct WindowTarget
{
    HWND                           hwnd = nullptr;
    ComPtr<IDXGISwapChain1>        swap;
    ComPtr<ID3D11RenderTargetView> rtv;
    int                            w = 0, h = 0;
    bool                           vsync = true;

    // A see-through window's: its swap chain is a visual DWM composes with
    // the alpha it has, not the window's own surface.
    bool                           transparent = false;
    // (The composition device is the backend's, one for every such window.)
    ComPtr<IDCompositionTarget>    comp_target;
    ComPtr<IDCompositionVisual>    comp_visual;

    // Frames presented since the buffers were made (P14): with two buffers
    // flipping in turn, the one drawn next was presented two frames ago once
    // both have been.
    int                            presented = 0;

    // The main window's: a swap chain that says when the display can take a
    // frame (DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT). The host
    // waits on `frame_wait` in its message wait instead of inside Present, so
    // a frame is built as late as it can be and the pump stays awake. A wait
    // that came through takes one of the frames the chain allows (two, see
    // make_swap): `frame_token` holds it until a Present gives it back, and
    // nobody waits again before -- waits without presents would use them up.
    UINT                           swap_flags  = 0;   // what ResizeBuffers must repeat
    HANDLE                         frame_wait  = nullptr;
    bool                           frame_token = false;
    // How many frames the chain was told it may have in flight (make_swap).
    UINT                           frame_latency = 1;
    // The last present came straight back with nothing shown (present()).
    bool                           occluded = false;

    void release_swap()
    {
        if (frame_wait)
            ::CloseHandle(frame_wait);
        frame_wait  = nullptr;
        frame_token = false;
        swap.Reset();
    }
    ~WindowTarget() { release_swap(); }
};

namespace {

struct Backend
{
    ComPtr<ID3D11Device>        dev;
    ComPtr<ID3D11DeviceContext> ctx;
    ComPtr<IDXGIFactory2>       factory;
    bool                        warp = false;
    // The see-through windows' composition device: one for all of them, made
    // with the first (one each made every popup pay for a device as it opened).
    ComPtr<IDCompositionDevice> comp;

    ComPtr<ID3D11VertexShader>  vs;
    ComPtr<ID3D11InputLayout>   layout;
    ComPtr<ID3D11PixelShader>   ps[6];   // main, blur, shadow, colorize, brightness, contrast
    ComPtr<ID3D11Buffer>        cb;
    ComPtr<ID3D11Buffer>        cb_vs;     // a ShaderEffect vertex stage's dil_Matrix, made when first asked
    ComPtr<ID3D11Buffer>        mesh_vbo;  // ...and the grid it runs over
    size_t                      mesh_size = 0;
    ComPtr<ID3D11Buffer>        vbo, ibo, fx_vbo;
    size_t                      vbo_size = 0, ibo_size = 0;
    ComPtr<ID3D11BlendState>    blend_on, blend_off;
    ComPtr<ID3D11BlendState>    blend_modes[(int)BlendMode::Count];   // made when first asked
    ComPtr<ID3D11RasterizerState>   raster;
    ComPtr<ID3D11DepthStencilState> depth_off;
    // Stencil-then-cover fills, by StencilMode, and a blend state that writes
    // no colour for the counting: made when first asked.
    ComPtr<ID3D11DepthStencilState> stencil_states[6];
    ComPtr<ID3D11BlendState>        blend_no_colour;
    ComPtr<ID3D11BlendState>        blend_lcd;   // ClearType glyphs (Variant::LcdText), made when first asked
    ComPtr<ID3D11SamplerState>  sampler;          // Linear: level 0 only, as GL's textures filter
    ComPtr<ID3D11SamplerState>  sampler_point;    // Sampler::Nearest, made when first asked
    ComPtr<ID3D11SamplerState>  sampler_mip;      // Sampler::Mipmap: trilinear, made when first asked
    std::vector<Texture>        textures;   // TextureId - 1
    std::vector<uint32_t>       free_ids;
    ComPtr<ID3D11ShaderResourceView> white;

    std::vector<Target>      targets;
    std::vector<CachedLayer> cache;
    std::vector<CustomShader> custom;

    // The backdrop copies a blend mode reads: one per format a
    // target has -- the swap chain's, the layers', render_to_rgba()'s --
    // grown and kept.
    struct Backdrop
    {
        ComPtr<ID3D11Texture2D>          tex;
        ComPtr<ID3D11ShaderResourceView> srv;
        int                              w = 0, h = 0;
        DXGI_FORMAT                      fmt = DXGI_FORMAT_UNKNOWN;
    } backdrop[3];

    // The shader variants, made the first time a command asks.
    ComPtr<ID3D11PixelShader> variants[(int)Variant::Count];
    bool                      variant_tried[(int)Variant::Count] = {};

    // Where render() draws its pass 0, and how big that is.
    ID3D11RenderTargetView* screen_rtv = nullptr;
    int                     screen_w = 0, screen_h = 0;

    int  gen   = 1;
    bool ready = false;
    bool lost  = false;
};

// The device made on a thread from the app's start (start_device), while the
// window, the fonts and the app's first frame are made: making it took 55-65 ms
// of a ~120 ms launch (an app's files, 2026-11-22). Whatever asks for the
// backend before that thread is done waits for it in be().
std::atomic<bool> g_early_pending{ false };
HANDLE            g_early_thread = nullptr;
thread_local bool t_early_thread = false;
// Written by that thread, read once it has ended.
bool              g_early_ok    = false;
bool              g_early_state = false;   // make_state() done there too
bool              g_early_lazy  = false;   // the main window's swap chain made at its first frame
DeviceInfo        g_early_info;
void (*g_early_ready)() = nullptr;         // called by that thread as it ends (the host's wake)
// Set by that thread once the device is made, just before g_early_ready(): from
// then on device_pending() answers false although the thread has not ended yet.
// Without it the frame that wake asked for could still see the device pending
// (the thread alive between the wake and its return), drop what it asked of the
// next frame, and the loop slept for good -- an app whose own window is never
// shown (an app's shell) has no paint or input to wake it again (2026-11-25).
std::atomic<bool> g_early_done{ false };
double            g_early_made_ms = 0.0, g_early_waited_ms = 0.0, g_early_started_ms = 0.0;

std::vector<WindowTarget*> g_windows;
bool                       g_force_warp = false;
DeviceInfo                 g_info;

// On the software rasteriser though nobody asked for it: the hardware device
// could not be made (make_device). When that was while making a lost device
// again -- a driver being updated has no adapter for a few seconds -- nothing
// ever looked for the hardware again and the app drew in software until it
// was closed. So it is looked for: when the displays change (display_changed),
// and for a minute after such a recovery (begin), every few seconds.
bool   g_warp_fallback  = false;
int    g_hw_probes_left = 0;
double g_hw_probe_at_ms = 0.0;
const double kHwProbeEveryMs = 5000.0;
const int    kHwProbes       = 12;

double clock_ms()
{
    LARGE_INTEGER f, c;
    ::QueryPerformanceFrequency(&f);
    ::QueryPerformanceCounter(&c);
    return (double)c.QuadPart * 1000.0 / (double)f.QuadPart;
}

Backend& be_raw()
{
    static Backend b;
    return b;
}

void wait_early()
{
    const double t0 = clock_ms();
    // DIL_TRACE_START: who waited (offsets in the exe, for a symbolizer), when it was for long.
    void*        stack[12] = {};
    const USHORT depth     = getenv("DIL_TRACE_START") ? ::CaptureStackBackTrace(1, 12, stack, nullptr) : 0;
    ::WaitForSingleObject(g_early_thread, INFINITE);
    g_early_waited_ms += clock_ms() - t0;
    if (depth && clock_ms() - t0 > 1.0)
    {
        const uintptr_t base = (uintptr_t)::GetModuleHandleW(nullptr);
        std::string     line;
        char            hex[24];
        for (USHORT i = 0; i < depth; ++i)
        {
            snprintf(hex, sizeof hex, " 0x%llx", (unsigned long long)((uintptr_t)stack[i] - base));
            line += hex;
        }
        ::dil::log_info("start", "waited %.1f ms for the device at%s", clock_ms() - t0, line.c_str());
    }
    g_early_pending.store(false, std::memory_order_release);
}

Backend& be()
{
    if (g_early_pending.load(std::memory_order_acquire) && !t_early_thread)
        wait_early();
    return be_raw();
}

// A ShaderEffect's bytecode, registered before main() by generated code, so
// it lives outside the Backend that lost() resets.
std::vector<CustomShader>& registry()
{
    static std::vector<CustomShader> r;
    return r;
}

FrameStats g_stats;

//-----------------------------------------------------------------------------
// Device
//-----------------------------------------------------------------------------

bool make_device(bool force_warp, DeviceInfo& info)
{
    Backend& b = be();
    const D3D_FEATURE_LEVEL levels[] = { D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1,
                                         D3D_FEATURE_LEVEL_10_0 };
    UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
#ifdef DIL_VIDEO
    // Decoding on this device: frames reach the screen with no copy through the
    // CPU. Only an app that asked for video. A device without it falls back below.
    flags |= D3D11_CREATE_DEVICE_VIDEO_SUPPORT;
#endif
    D3D_FEATURE_LEVEL got{};
    HRESULT hr = E_FAIL;
    b.warp = false;
    if (!force_warp)
    {
        hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags, levels, (UINT)_countof(levels),
                               D3D11_SDK_VERSION, b.dev.ReleaseAndGetAddressOf(), &got, b.ctx.ReleaseAndGetAddressOf());
        if (hr == E_INVALIDARG)   // no 11.1 runtime: try without it
            hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags, levels + 1,
                                   (UINT)_countof(levels) - 1, D3D11_SDK_VERSION, b.dev.ReleaseAndGetAddressOf(),
                                   &got, b.ctx.ReleaseAndGetAddressOf());
    }
#ifdef DIL_VIDEO
    if (FAILED(hr) && !force_warp)
    {
        // A GPU with no video decoding: the same device without it (videos decode in software).
        flags &= ~(UINT)D3D11_CREATE_DEVICE_VIDEO_SUPPORT;
        hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags, levels + 1, (UINT)_countof(levels) - 1,
                               D3D11_SDK_VERSION, b.dev.ReleaseAndGetAddressOf(), &got, b.ctx.ReleaseAndGetAddressOf());
    }
#endif
    if (FAILED(hr))
    {
        // RDP, a VM, the basic display adapter: the software rasteriser, so the
        // app always runs (decision 11).
        b.warp = true;
#ifdef DIL_VIDEO
        flags &= ~(UINT)D3D11_CREATE_DEVICE_VIDEO_SUPPORT;
#endif
        hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, flags, levels + 1, (UINT)_countof(levels) - 1,
                               D3D11_SDK_VERSION, b.dev.ReleaseAndGetAddressOf(), &got, b.ctx.ReleaseAndGetAddressOf());
    }
    if (FAILED(hr))
    {
        complain("D3D11CreateDevice", hr);
        return false;
    }

#ifdef DIL_VIDEO
    // The decoder thread and the frame thread share this device.
    if (flags & D3D11_CREATE_DEVICE_VIDEO_SUPPORT)
    {
        ComPtr<ID3D10Multithread> mt;
        if (SUCCEEDED(b.dev.As(&mt)))
            mt->SetMultithreadProtected(TRUE);
    }
#endif

    ComPtr<IDXGIDevice> dxgi;
    ComPtr<IDXGIAdapter> adapter;
    b.factory.Reset();
    if (SUCCEEDED(b.dev.As(&dxgi)) && SUCCEEDED(dxgi->GetAdapter(adapter.GetAddressOf())))
    {
        adapter->GetParent(IID_PPV_ARGS(b.factory.GetAddressOf()));
        DXGI_ADAPTER_DESC ad{};
        if (SUCCEEDED(adapter->GetDesc(&ad)))
        {
            char name[128] = {};
            WideCharToMultiByte(CP_UTF8, 0, ad.Description, -1, name, (int)sizeof name - 1, nullptr, nullptr);
            snprintf(info.text, sizeof info.text, "Direct3D 11 (%s%s)", name, b.warp ? ", WARP" : "");
        }
    }
    if (!info.text[0])
        snprintf(info.text, sizeof info.text, "Direct3D 11%s", b.warp ? " (WARP)" : "");
    info.warp = b.warp;
    g_warp_fallback = b.warp && !force_warp;
    return b.factory != nullptr;
}

// Whether a hardware device could be made now: asked without making one (no
// device asked back, D3D11CreateDevice answers S_FALSE when it could).
bool hardware_back()
{
    const D3D_FEATURE_LEVEL levels[] = { D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1, D3D_FEATURE_LEVEL_10_0 };
    return SUCCEEDED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT,
                                       levels, (UINT)_countof(levels), D3D11_SDK_VERSION, nullptr, nullptr, nullptr));
}

// On the software rasteriser by fallback, and the hardware is there again: the
// device is taken for lost, so the next begin() makes everything again on it.
void leave_warp_if_possible()
{
    Backend& b = be_raw();
    if (!g_warp_fallback || !b.dev || b.lost || !hardware_back())
        return;
    ::dil::log_info("dil", "Direct3D 11: a hardware adapter is back; leaving the software rasteriser");
    b.lost = true;
}

ComPtr<ID3D11PixelShader> make_ps(const void* code, size_t size)
{
    ComPtr<ID3D11PixelShader> ps;
    Backend&                  b = be();
    const HRESULT             hr = b.dev->CreatePixelShader(code, size, nullptr, ps.GetAddressOf());
    if (FAILED(hr))
        complain("CreatePixelShader", hr);
    return ps;
}

ID3D11PixelShader* effect_ps(EffectKind k)
{
    Backend& b = be();
    int i = -1;
    const void* code = nullptr;
    size_t size = 0;
    switch (k)
    {
    case EffectKind::Blur:       i = 1; code = kPsBlur;       size = sizeof kPsBlur;       break;
    case EffectKind::Shadow:     i = 2; code = kPsShadow;     size = sizeof kPsShadow;     break;
    default: return nullptr;
    }
    if (!b.ps[i])
        b.ps[i] = make_ps(code, size);
    return b.ps[i].Get();
}

ID3D11PixelShader* custom_ps(const char* glsl)
{
    if (!glsl || !*glsl)
        return nullptr;
    Backend& b = be();
    for (CustomShader& c : b.custom)
        if (c.glsl == glsl)
            return c.ps.Get();
    CustomShader c;
    c.glsl  = glsl;
    c.tried = true;
    for (const CustomShader& r : registry())
        if (r.glsl == glsl)
        {
            c.code = r.code;
            break;
        }
    if (c.code.empty())
        ::dil::log_error("dil", "a ShaderEffect has no Direct3D 11 shader: dilc did not translate it "
                                 "(build with dilc --hlsl-fxc)");
    else
        c.ps = make_ps(c.code.data(), c.code.size());
    b.custom.push_back(std::move(c));
    return b.custom.back().ps.Get();
}

// A shader variant's pixel shader, or null: nothing registered one (the command
// is drawn with the main shader) or it would not load.
ID3D11PixelShader* variant_ps(Variant v)
{
    Backend& b = be();
    const int i = (int)v;
    if (i <= 0 || i >= (int)Variant::Count)
        return nullptr;
    if (b.variants[i] || b.variant_tried[i])
        return b.variants[i].Get();
    const VariantShader* s = variant_shader(v);
    if (!s || !s->d3d11)
        return nullptr;
    b.variant_tried[i] = true;
    b.variants[i] = make_ps(s->d3d11, s->d3d11_size);
    return b.variants[i].Get();
}

// A ShaderEffect's vertex stage: dilc's vs_4_0 bytecode,
// registered under its text like a pixel shader's.
ID3D11VertexShader* custom_vs(const char* glsl)
{
    if (!glsl || !*glsl)
        return nullptr;
    Backend& b = be();
    for (CustomShader& c : b.custom)
        if (c.glsl == glsl && c.vs)
            return c.vs.Get();
    for (const CustomShader& r : registry())
        if (r.glsl == glsl)
        {
            CustomShader c;
            c.glsl  = glsl;
            c.tried = true;
            c.code  = r.code;
            const HRESULT hr = b.dev->CreateVertexShader(c.code.data(), c.code.size(), nullptr, c.vs.GetAddressOf());
            if (FAILED(hr))
            {
                complain("CreateVertexShader", hr);
                return nullptr;
            }
            b.custom.push_back(std::move(c));
            return b.custom.back().vs.Get();
        }
    ::dil::log_error("dil", "a ShaderEffect's vertex stage has no Direct3D 11 shader: dilc did not translate it "
                             "(build with dilc --hlsl-fxc)");
    return nullptr;
}

//-----------------------------------------------------------------------------
// Layer targets
//-----------------------------------------------------------------------------

int take_target(int w, int h, bool mips = false)
{
    Backend& b = be();
    if (w <= 0 || h <= 0)
        return -1;
    if (w > 4096) w = 4096;
    if (h > 4096) h = 4096;

    for (size_t i = 0; i < b.targets.size(); ++i)
        if (!b.targets[i].busy && !b.targets[i].held && b.targets[i].w == w && b.targets[i].h == h &&
            b.targets[i].mips == mips)
        {
            b.targets[i].busy = true;
            b.targets[i].idle = 0;
            return (int)i;
        }

    Target t;
    t.w    = w;
    t.h    = h;
    t.mips = mips;
    D3D11_TEXTURE2D_DESC d{};
    d.Width            = (UINT)w;
    d.Height           = (UINT)h;
    d.MipLevels        = mips ? 0 : 1;   // 0: the whole chain
    d.ArraySize        = 1;
    d.Format           = DXGI_FORMAT_R8G8B8A8_UNORM;
    d.SampleDesc.Count = 1;
    d.Usage            = D3D11_USAGE_DEFAULT;
    d.BindFlags        = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    d.MiscFlags        = mips ? D3D11_RESOURCE_MISC_GENERATE_MIPS : 0;
    HRESULT hr = b.dev->CreateTexture2D(&d, nullptr, t.tex.GetAddressOf());
    if (SUCCEEDED(hr))
        hr = b.dev->CreateRenderTargetView(t.tex.Get(), nullptr, t.rtv.GetAddressOf());
    if (SUCCEEDED(hr))
        hr = b.dev->CreateShaderResourceView(t.tex.Get(), nullptr, t.srv.GetAddressOf());
    if (FAILED(hr))
    {
        complain("layer texture", hr);
        return -1;
    }
    t.busy = true;
    b.targets.push_back(std::move(t));
    return (int)b.targets.size() - 1;
}

void free_targets()
{
    for (Target& t : be().targets)
        t.busy = false;
}

// Target `t`'s stencil, made the first time a pass needs one. False when it
// cannot be had; the pass's stencil commands are then not drawn.
bool attach_stencil(Target& t)
{
    if (t.dsv)
        return true;
    D3D11_TEXTURE2D_DESC d{};
    d.Width            = (UINT)t.w;
    d.Height           = (UINT)t.h;
    d.MipLevels        = 1;
    d.ArraySize        = 1;
    d.Format           = DXGI_FORMAT_D24_UNORM_S8_UINT;
    d.SampleDesc.Count = 1;
    d.Usage            = D3D11_USAGE_DEFAULT;
    d.BindFlags        = D3D11_BIND_DEPTH_STENCIL;
    HRESULT hr = be().dev->CreateTexture2D(&d, nullptr, t.ds.GetAddressOf());
    if (SUCCEEDED(hr))
        hr = be().dev->CreateDepthStencilView(t.ds.Get(), nullptr, t.dsv.GetAddressOf());
    if (FAILED(hr))
    {
        complain("layer stencil", hr);
        t.ds.Reset();
        t.dsv.Reset();
        return false;
    }
    return true;
}

// What a command does with the stencil (StencilMode): see dil_gl.cpp's
// set_stencil(). Null for None, or when it cannot be made.
ID3D11DepthStencilState* stencil_state(StencilMode m)
{
    Backend& b = be();
    const int i = (int)m;
    if (m == StencilMode::None || i >= 6)
        return nullptr;
    if (b.stencil_states[i])
        return b.stencil_states[i].Get();
    D3D11_DEPTH_STENCIL_DESC d{};
    d.DepthEnable      = FALSE;
    d.StencilEnable    = TRUE;
    d.StencilReadMask  = 0xFF;
    d.StencilWriteMask = 0xFF;
    D3D11_DEPTH_STENCILOP_DESC op{ D3D11_STENCIL_OP_KEEP, D3D11_STENCIL_OP_KEEP, D3D11_STENCIL_OP_KEEP,
                                   D3D11_COMPARISON_ALWAYS };
    d.FrontFace = d.BackFace = op;
    switch (m)
    {
    case StencilMode::FillNonZero:
        // A layer is drawn upside down, which turns every triangle over and
        // leaves the count's being 0 or not as it was.
        d.FrontFace.StencilPassOp = D3D11_STENCIL_OP_INCR;
        d.BackFace.StencilPassOp  = D3D11_STENCIL_OP_DECR;
        break;
    case StencilMode::FillEvenOdd:
        d.StencilWriteMask        = 0x01;
        d.FrontFace.StencilPassOp = d.BackFace.StencilPassOp = D3D11_STENCIL_OP_INVERT;
        break;
    case StencilMode::Fringe:
        d.StencilWriteMask      = 0x00;
        d.FrontFace.StencilFunc = d.BackFace.StencilFunc = D3D11_COMPARISON_EQUAL;
        break;
    case StencilMode::CoverNonZero:
    case StencilMode::CoverEvenOdd:
        d.StencilReadMask       = m == StencilMode::CoverNonZero ? 0xFF : 0x01;
        d.FrontFace.StencilFunc = d.BackFace.StencilFunc = D3D11_COMPARISON_NOT_EQUAL;
        d.FrontFace.StencilPassOp = d.BackFace.StencilPassOp = D3D11_STENCIL_OP_ZERO;
        d.FrontFace.StencilFailOp = d.BackFace.StencilFailOp = D3D11_STENCIL_OP_ZERO;
        break;
    default:
        break;
    }
    if (FAILED(b.dev->CreateDepthStencilState(&d, b.stencil_states[i].GetAddressOf())))
        return nullptr;
    return b.stencil_states[i].Get();
}

ID3D11BlendState* blend_no_colour()
{
    Backend& b = be();
    if (!b.blend_no_colour)
    {
        D3D11_BLEND_DESC bd{};
        bd.RenderTarget[0].BlendEnable           = FALSE;
        bd.RenderTarget[0].SrcBlend              = D3D11_BLEND_ONE;
        bd.RenderTarget[0].DestBlend             = D3D11_BLEND_ZERO;
        bd.RenderTarget[0].BlendOp               = D3D11_BLEND_OP_ADD;
        bd.RenderTarget[0].SrcBlendAlpha         = D3D11_BLEND_ONE;
        bd.RenderTarget[0].DestBlendAlpha        = D3D11_BLEND_ZERO;
        bd.RenderTarget[0].BlendOpAlpha          = D3D11_BLEND_OP_ADD;
        bd.RenderTarget[0].RenderTargetWriteMask = 0;
        b.dev->CreateBlendState(&bd, b.blend_no_colour.GetAddressOf());
    }
    return b.blend_no_colour.Get();
}

// Variant::LcdText's dual-source blend: each colour channel hidden by its own
// subpixel's coverage (the shader's second output), alpha as ever.
ID3D11BlendState* blend_lcd()
{
    Backend& b = be();
    if (!b.blend_lcd)
    {
        D3D11_BLEND_DESC bd{};
        bd.RenderTarget[0].BlendEnable           = TRUE;
        bd.RenderTarget[0].SrcBlend              = D3D11_BLEND_ONE;
        bd.RenderTarget[0].DestBlend             = D3D11_BLEND_INV_SRC1_COLOR;
        bd.RenderTarget[0].BlendOp               = D3D11_BLEND_OP_ADD;
        bd.RenderTarget[0].SrcBlendAlpha         = D3D11_BLEND_ONE;
        bd.RenderTarget[0].DestBlendAlpha        = D3D11_BLEND_INV_SRC_ALPHA;
        bd.RenderTarget[0].BlendOpAlpha          = D3D11_BLEND_OP_ADD;
        bd.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
        if (FAILED(b.dev->CreateBlendState(&bd, b.blend_lcd.GetAddressOf())))
            return nullptr;
    }
    return b.blend_lcd.Get();
}

void trim_targets()
{
    Backend& b = be();
    std::vector<int>    remap(b.targets.size(), -1);
    std::vector<Target> kept;
    kept.reserve(b.targets.size());
    for (size_t i = 0; i < b.targets.size(); ++i)
    {
        Target& t = b.targets[i];
        if (t.held || t.busy)
            t.idle = 0;
        else
            ++t.idle;
        if (t.idle <= 60)
        {
            remap[i] = (int)kept.size();
            kept.push_back(std::move(t));
        }
    }
    b.targets.swap(kept);
    for (CachedLayer& c : b.cache)
        c.target = c.target >= 0 ? remap[(size_t)c.target] : -1;
}

//-----------------------------------------------------------------------------
// Buffers and state
//-----------------------------------------------------------------------------

bool ensure_buffer(ComPtr<ID3D11Buffer>& buf, size_t& have, size_t need, UINT bind)
{
    Backend& b = be();
    if (buf && have >= need)
        return true;
    size_t size = have ? have : 64 * 1024;
    while (size < need)
        size *= 2;
    D3D11_BUFFER_DESC d{};
    d.ByteWidth      = (UINT)size;
    d.Usage          = D3D11_USAGE_DYNAMIC;
    d.BindFlags      = bind;
    d.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    buf.Reset();
    const HRESULT hr = b.dev->CreateBuffer(&d, nullptr, buf.GetAddressOf());
    if (FAILED(hr))
    {
        complain("CreateBuffer", hr);
        have = 0;
        return false;
    }
    have = size;
    return true;
}

bool upload(ID3D11Buffer* buf, const void* data, size_t n)
{
    D3D11_MAPPED_SUBRESOURCE m{};
    if (FAILED(be().ctx->Map(buf, 0, D3D11_MAP_WRITE_DISCARD, 0, &m)))
        return false;
    memcpy(m.pData, data, n);
    be().ctx->Unmap(buf, 0);
    return true;
}

bool make_state()
{
    Backend& b = be();
    HRESULT  hr;

    hr = b.dev->CreateVertexShader(kVsMain, sizeof kVsMain, nullptr, b.vs.GetAddressOf());
    if (FAILED(hr)) { complain("CreateVertexShader", hr); return false; }
    b.ps[0] = make_ps(kPsMain, sizeof kPsMain);
    if (!b.ps[0])
        return false;

    const D3D11_INPUT_ELEMENT_DESC el[] = {
        { "POSITION", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 8, D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "COLOR", 0, DXGI_FORMAT_R8G8B8A8_UNORM, 0, 16, D3D11_INPUT_PER_VERTEX_DATA, 0 },
    };
    static_assert(sizeof(DrawVert) == 20, "the input layout is written for a 20-byte DrawVert");
    hr = b.dev->CreateInputLayout(el, 3, kVsMain, sizeof kVsMain, b.layout.GetAddressOf());
    if (FAILED(hr)) { complain("CreateInputLayout", hr); return false; }

    D3D11_BUFFER_DESC cbd{};
    cbd.ByteWidth      = sizeof(Consts);
    cbd.Usage          = D3D11_USAGE_DYNAMIC;
    cbd.BindFlags      = D3D11_BIND_CONSTANT_BUFFER;
    cbd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    hr = b.dev->CreateBuffer(&cbd, nullptr, b.cb.GetAddressOf());
    if (FAILED(hr)) { complain("constant buffer", hr); return false; }

    D3D11_BLEND_DESC bd{};
    bd.RenderTarget[0].BlendEnable           = TRUE;
    bd.RenderTarget[0].SrcBlend              = D3D11_BLEND_ONE;
    bd.RenderTarget[0].DestBlend             = D3D11_BLEND_INV_SRC_ALPHA;
    bd.RenderTarget[0].BlendOp               = D3D11_BLEND_OP_ADD;
    bd.RenderTarget[0].SrcBlendAlpha         = D3D11_BLEND_ONE;
    bd.RenderTarget[0].DestBlendAlpha        = D3D11_BLEND_INV_SRC_ALPHA;
    bd.RenderTarget[0].BlendOpAlpha          = D3D11_BLEND_OP_ADD;
    bd.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    hr = b.dev->CreateBlendState(&bd, b.blend_on.GetAddressOf());
    if (FAILED(hr)) { complain("blend state", hr); return false; }
    bd.RenderTarget[0].BlendEnable = FALSE;
    hr = b.dev->CreateBlendState(&bd, b.blend_off.GetAddressOf());
    if (FAILED(hr)) { complain("blend state", hr); return false; }

    D3D11_RASTERIZER_DESC rd{};
    rd.FillMode        = D3D11_FILL_SOLID;
    rd.CullMode        = D3D11_CULL_NONE;
    rd.ScissorEnable   = TRUE;
    rd.DepthClipEnable = TRUE;
    hr = b.dev->CreateRasterizerState(&rd, b.raster.GetAddressOf());
    if (FAILED(hr)) { complain("rasterizer state", hr); return false; }

    D3D11_DEPTH_STENCIL_DESC dd{};
    dd.DepthEnable   = FALSE;
    dd.StencilEnable = FALSE;
    hr = b.dev->CreateDepthStencilState(&dd, b.depth_off.GetAddressOf());
    if (FAILED(hr)) { complain("depth state", hr); return false; }

    D3D11_SAMPLER_DESC sd{};
    sd.Filter   = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    // Level 0 only: a texture another Image had mipmapped is
    // filtered through its mips only by a command that asks for Mipmap.
    sd.MaxLOD   = 0.0f;
    hr = b.dev->CreateSamplerState(&sd, b.sampler.GetAddressOf());
    if (FAILED(hr)) { complain("sampler", hr); return false; }

    // Something to sample when a command has no texture.
    const uint32_t one = 0xFFFFFFFFu;
    D3D11_TEXTURE2D_DESC td{};
    td.Width = td.Height = 1;
    td.MipLevels = td.ArraySize = 1;
    td.Format           = DXGI_FORMAT_R8G8B8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage            = D3D11_USAGE_IMMUTABLE;
    td.BindFlags        = D3D11_BIND_SHADER_RESOURCE;
    D3D11_SUBRESOURCE_DATA sr{ &one, 4, 4 };
    ComPtr<ID3D11Texture2D> wt;
    hr = b.dev->CreateTexture2D(&td, &sr, wt.GetAddressOf());
    if (SUCCEEDED(hr))
        hr = b.dev->CreateShaderResourceView(wt.Get(), nullptr, b.white.GetAddressOf());
    if (FAILED(hr)) { complain("white texture", hr); return false; }
    return true;
}

void drop_all()
{
    Backend& b = be();
    const int gen = b.gen + 1;
    b = Backend{};
    b.gen = gen;
}

} // namespace

//-----------------------------------------------------------------------------
// dil::gpu::d3d11: the interface dil_gpu.cpp forwards to
//-----------------------------------------------------------------------------

// Not waiting for a device still made on the thread: the font atlas asks at
// every frame's start, and that thread never moves the generation.
int  generation() { return be_raw().gen; }
bool ready()      { return be().ready && !be().lost; }
const FrameStats& last_stats() { return g_stats; }

bool init()
{
    Backend& b = be();
    if (b.ready)
        return true;
    if (!b.dev)
    {
        ::dil::log_error("dil", "gpu::init() before a Direct3D 11 device was made");
        return false;
    }
    const bool made = g_early_state && !g_early_pending.load(std::memory_order_acquire);
    g_early_state   = false;   // (a device made again later makes its own)
    if (!made && !make_state())
        return false;
    b.ready = true;
    draw_shared().screen_rows_up = false;
    b.lost  = false;
    return true;
}

void shutdown()
{
    Backend& b = be();
    const int gen = b.gen;
    b = Backend{};
    b.gen = gen;
}

void lost()
{
    // The device is gone or is about to be replaced: forget every texture.
    // Whoever kept the pixels uploads them again against the new generation.
    drop_all();
}

namespace {

TextureId keep_texture(Backend& b, Texture&& t)
{
    uint32_t id;
    if (!b.free_ids.empty())
    {
        id = b.free_ids.back();
        b.free_ids.pop_back();
        b.textures[id - 1] = std::move(t);
    }
    else
    {
        b.textures.push_back(std::move(t));
        id = (uint32_t)b.textures.size();
    }
    return (TextureId)id;
}

// The textures asked for before there was a device, made now from their pixels.
void make_waiting(Backend& b)
{
    for (Texture& t : b.textures)
    {
        if (!t.waiting)
            continue;
        t.waiting = false;
        D3D11_TEXTURE2D_DESC d{};
        d.Width            = (UINT)t.w;
        d.Height           = (UINT)t.h;
        d.MipLevels        = d.ArraySize = 1;
        d.Format           = t.fmt == Format::R8 ? DXGI_FORMAT_R8_UNORM : DXGI_FORMAT_R8G8B8A8_UNORM;
        d.SampleDesc.Count = 1;
        d.Usage            = D3D11_USAGE_DEFAULT;
        d.BindFlags        = D3D11_BIND_SHADER_RESOURCE;
        D3D11_SUBRESOURCE_DATA sr{ t.pixels.data(), (UINT)t.w * (t.fmt == Format::R8 ? 1u : 4u), 0 };
        HRESULT hr = b.dev->CreateTexture2D(&d, &sr, t.tex.ReleaseAndGetAddressOf());
        if (SUCCEEDED(hr))
            hr = b.dev->CreateShaderResourceView(t.tex.Get(), nullptr, t.srv.ReleaseAndGetAddressOf());
        if (FAILED(hr))
            complain("CreateTexture2D (waited for the device)", hr);
        std::vector<uint8_t>().swap(t.pixels);
    }
}

} // namespace

// The backend made ready to draw with: the device made on the thread waited
// for, its states and the textures asked for meanwhile made, when no window's
// first begin() has done that yet.
Backend& ready_be()
{
    Backend& b = be();
    if (!b.ready && b.dev && !b.lost)
    {
        if (g_early_ok && !g_info.text[0])
            g_info = g_early_info;
        if (init())
            make_waiting(b);
    }
    return b;
}

TextureId create_texture(int w, int h, Format fmt, const void* pixels)
{
    if (w <= 0 || h <= 0)
        return 0;
    if (g_early_pending.load(std::memory_order_acquire))
    {
        // The device not made yet: an id now, the texture once it is.
        Texture t;
        t.fmt     = fmt;
        t.w       = w;
        t.h       = h;
        t.waiting = true;
        const size_t n = (size_t)w * (size_t)h * (fmt == Format::R8 ? 1 : 4);
        if (pixels)
            t.pixels.assign((const uint8_t*)pixels, (const uint8_t*)pixels + n);
        else
            t.pixels.assign(n, 0);
        return keep_texture(be_raw(), std::move(t));
    }
    Backend& b = ready_be();
    if (!b.ready)
        return 0;
    D3D11_TEXTURE2D_DESC d{};
    d.Width = (UINT)w;
    d.Height = (UINT)h;
    d.MipLevels = d.ArraySize = 1;
    d.Format           = fmt == Format::R8 ? DXGI_FORMAT_R8_UNORM : DXGI_FORMAT_R8G8B8A8_UNORM;
    d.SampleDesc.Count = 1;
    d.Usage            = D3D11_USAGE_DEFAULT;
    d.BindFlags        = D3D11_BIND_SHADER_RESOURCE;
    std::vector<uint8_t> zero;
    D3D11_SUBRESOURCE_DATA sr{};
    if (!pixels)
    {
        zero.assign((size_t)w * (size_t)h * (fmt == Format::R8 ? 1 : 4), 0);
        pixels = zero.data();
    }
    sr.pSysMem     = pixels;
    sr.SysMemPitch = (UINT)w * (fmt == Format::R8 ? 1u : 4u);

    Texture t;
    t.fmt = fmt;
    t.w   = w;
    t.h   = h;
    HRESULT hr = b.dev->CreateTexture2D(&d, &sr, t.tex.GetAddressOf());
    if (SUCCEEDED(hr))
        hr = b.dev->CreateShaderResourceView(t.tex.Get(), nullptr, t.srv.GetAddressOf());
    if (FAILED(hr))
    {
        complain("CreateTexture2D", hr);
        return 0;
    }
    return keep_texture(b, std::move(t));
}

void update_texture(TextureId tex, int x, int y, int w, int h, Format fmt, const void* pixels)
{
    note_texture(tex);   // a layer that drew it is stale (B2)
    {
        // Still waiting for the device: into the pixels it will be made from.
        Backend& r = be_raw();
        if (tex != 0 && tex <= r.textures.size() && r.textures[tex - 1].waiting)
        {
            Texture&     t  = r.textures[tex - 1];
            const size_t bp = fmt == Format::R8 ? 1 : 4;
            if (!pixels || fmt != t.fmt || x < 0 || y < 0 || w <= 0 || h <= 0 || x + w > t.w || y + h > t.h)
                return;
            for (int row = 0; row < h; ++row)
                memcpy(&t.pixels[((size_t)(y + row) * (size_t)t.w + (size_t)x) * bp],
                       (const uint8_t*)pixels + (size_t)row * (size_t)w * bp, (size_t)w * bp);
            return;
        }
    }
    Backend& b = ready_be();
    if (!b.ready || tex == 0 || tex > b.textures.size() || w <= 0 || h <= 0 || !pixels || !b.textures[tex - 1].tex)
        return;
    // A box outside the texture is undefined to D3D (a crash inside the driver on
    // some), where GL would only raise an error: refuse it.
    const Texture& t = b.textures[tex - 1];
    if (x < 0 || y < 0 || x + w > t.w || y + h > t.h)
    {
        ::dil::log_warning("dil", "update_texture: %dx%d at %d,%d is outside the %dx%d texture", w, h, x, y, t.w, t.h);
        return;
    }
    if (fmt != t.fmt)
    {
        ::dil::log_warning("dil", "update_texture: pixels are format %d, the texture is %d", (int)fmt, (int)t.fmt);
        return;
    }
    D3D11_BOX box{ (UINT)x, (UINT)y, 0, (UINT)(x + w), (UINT)(y + h), 1 };
    b.ctx->UpdateSubresource(b.textures[tex - 1].tex.Get(), 0, &box, pixels,
                             (UINT)w * (fmt == Format::R8 ? 1u : 4u), 0);
}

TextureId create_target_texture(int w, int h)
{
    Backend& b = ready_be();
    if (!b.ready || w <= 0 || h <= 0)
        return 0;
    D3D11_TEXTURE2D_DESC d{};
    d.Width            = (UINT)w;
    d.Height           = (UINT)h;
    d.MipLevels        = 1;
    d.ArraySize        = 1;
    d.Format           = DXGI_FORMAT_R8G8B8A8_UNORM;
    d.SampleDesc.Count = 1;
    d.Usage            = D3D11_USAGE_DEFAULT;
    d.BindFlags        = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    Texture t;
    t.fmt = Format::RGBA8;
    t.w   = w;
    t.h   = h;
    HRESULT hr = b.dev->CreateTexture2D(&d, nullptr, t.tex.GetAddressOf());
    if (SUCCEEDED(hr))
        hr = b.dev->CreateShaderResourceView(t.tex.Get(), nullptr, t.srv.GetAddressOf());
    if (FAILED(hr))
    {
        complain("CreateTexture2D (target)", hr);
        return 0;
    }
    return keep_texture(b, std::move(t));
}

void* native_device() { return ready_be().ready ? (void*)be().dev.Get() : nullptr; }

void* native_texture(TextureId tex)
{
    Backend& b = ready_be();
    if (!b.ready || tex == 0 || tex > b.textures.size())
        return nullptr;
    return (void*)b.textures[tex - 1].tex.Get();
}

bool make_mipmapped(TextureId tex)
{
    Backend& b = ready_be();
    if (!b.ready || tex == 0 || tex > b.textures.size() || !b.textures[tex - 1].tex)
        return false;
    Texture& t = b.textures[tex - 1];
    if (t.fmt != Format::RGBA8)
        return false;
    // A texture of one level cannot grow more: a new one with the whole
    // chain, level 0 copied across, the rest made from it.
    D3D11_TEXTURE2D_DESC d{};
    d.Width            = (UINT)t.w;
    d.Height           = (UINT)t.h;
    d.MipLevels        = 0;
    d.ArraySize        = 1;
    d.Format           = DXGI_FORMAT_R8G8B8A8_UNORM;
    d.SampleDesc.Count = 1;
    d.Usage            = D3D11_USAGE_DEFAULT;
    d.BindFlags        = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
    d.MiscFlags        = D3D11_RESOURCE_MISC_GENERATE_MIPS;
    ComPtr<ID3D11Texture2D>          nt;
    ComPtr<ID3D11ShaderResourceView> ns;
    HRESULT hr = b.dev->CreateTexture2D(&d, nullptr, nt.GetAddressOf());
    if (SUCCEEDED(hr))
        hr = b.dev->CreateShaderResourceView(nt.Get(), nullptr, ns.GetAddressOf());
    if (FAILED(hr))
    {
        complain("mipmapped texture", hr);
        return false;
    }
    b.ctx->CopySubresourceRegion(nt.Get(), 0, 0, 0, 0, t.tex.Get(), 0, nullptr);
    b.ctx->GenerateMips(ns.Get());
    t.tex = nt;
    t.srv = ns;
    return true;
}

void destroy_texture(TextureId tex)
{
    note_texture(tex);   // a layer that drew it is stale (B2)
    {
        // One still waiting for the device: only its pixels to let go of.
        Backend& r = be_raw();
        if (tex != 0 && tex <= r.textures.size() && r.textures[tex - 1].waiting)
        {
            r.textures[tex - 1] = Texture{};
            r.free_ids.push_back(tex);
            return;
        }
    }
    Backend& b = be();
    // An empty slot is already on free_ids (as Metal's and Vulkan's tex_of() refuse it): a second destroy
    // pushed it again, and two later textures shared one slot.
    if (!b.ready || tex == 0 || tex > b.textures.size() || !b.textures[tex - 1].tex)
        return;
    b.textures[tex - 1] = Texture{};
    b.free_ids.push_back(tex);
}

namespace {

void set_consts(const float proj[4], float premul, float r8, const EffectParams* fx, int w, int h, float step_x,
                float step_y, const VariantParams* vp = nullptr, const CustomEffect* ce = nullptr)
{
    Backend& b = be();
    Consts   c{};
    memcpy(c.proj, proj, sizeof c.proj);
    if (vp)
        memcpy(c.p, vp->p, sizeof c.p);
    c.flags[0] = premul;
    c.flags[1] = r8;
    if (fx)
    {
        c.effect[0] = step_x;
        c.effect[1] = step_y;
        c.effect[2] = fx->radius;
        c.effect[3] = fx->amount;
        c.color[0]  = (float)(fx->color & 0xFFu) / 255.0f;
        c.color[1]  = (float)((fx->color >> 8) & 0xFFu) / 255.0f;
        c.color[2]  = (float)((fx->color >> 16) & 0xFFu) / 255.0f;
        c.color[3]  = (float)((fx->color >> 24) & 0xFFu) / 255.0f;
        c.offset[0] = w > 0 ? fx->offset_x / (float)w : 0.0f;
        c.offset[1] = h > 0 ? fx->offset_y / (float)h : 0.0f;
        if (ce)
            memcpy(c.u, ce->u, sizeof c.u);
    }
    upload(b.cb.Get(), &c, sizeof c);
    ID3D11Buffer* cbs[1] = { b.cb.Get() };
    b.ctx->VSSetConstantBuffers(0, 1, cbs);
    b.ctx->PSSetConstantBuffers(0, 1, cbs);
}

// Pixels of the box -> clip space, y down (see the file comment).
void proj_of(float x0, float y0, float x1, float y1, float out[4])
{
    out[0] = 2.0f / (x1 - x0);
    out[1] = -2.0f / (y1 - y0);
    out[2] = -1.0f - 2.0f * x0 / (x1 - x0);
    out[3] = 1.0f + 2.0f * y0 / (y1 - y0);
}

void set_viewport(int w, int h)
{
    D3D11_VIEWPORT vp{ 0.0f, 0.0f, (float)w, (float)h, 0.0f, 1.0f };
    be().ctx->RSSetViewports(1, &vp);
}

void set_target(ID3D11RenderTargetView* rtv)
{
    ID3D11RenderTargetView* r[1] = { rtv };
    be().ctx->OMSetRenderTargets(1, r, nullptr);
}

// Copies `r` of `src` (format `fmt`) into the backdrop for that format, grown
// as needed; its srv and size, for the map. Chosen by the format, not by who
// asks: the screen's draw serves both the swap chain (BGRA) and
// render_to_rgba()'s target (RGBA), and a copy between the two format groups
// is invalid -- one backdrop for "the screen" made in the first one's format
// left a blend mode reading a stale backdrop after a grab, or the other way
// round (review 2026-11-03).
ID3D11ShaderResourceView* copy_backdrop(ID3D11Resource* src, DXGI_FORMAT fmt, const BackdropRegion& r, int& cw,
                                        int& ch)
{
    Backend& b = be();
    Backend::Backdrop* pick = nullptr;
    for (Backend::Backdrop& k : b.backdrop)
        if (k.tex && k.fmt == fmt)
            pick = &k;
    for (Backend::Backdrop& k : b.backdrop)
        if (!pick && !k.tex)
            pick = &k;
    if (!pick)
        pick = &b.backdrop[0];   // a fourth format: there are three
    auto& d = *pick;
    if (!d.tex || d.w < r.w || d.h < r.h || d.fmt != fmt)
    {
        if (d.fmt != fmt)
            d.w = d.h = 0;   // its size was the other format's texture's
        int w = d.w > r.w ? d.w : r.w, h = d.h > r.h ? d.h : r.h;
        w = (w + 63) & ~63;
        h = (h + 63) & ~63;
        D3D11_TEXTURE2D_DESC td{};
        td.Width            = (UINT)w;
        td.Height           = (UINT)h;
        td.MipLevels        = 1;
        td.ArraySize        = 1;
        td.Format           = fmt;
        td.SampleDesc.Count = 1;
        td.Usage            = D3D11_USAGE_DEFAULT;
        td.BindFlags        = D3D11_BIND_SHADER_RESOURCE;
        d = {};
        HRESULT hr = b.dev->CreateTexture2D(&td, nullptr, d.tex.GetAddressOf());
        if (SUCCEEDED(hr))
            hr = b.dev->CreateShaderResourceView(d.tex.Get(), nullptr, d.srv.GetAddressOf());
        if (FAILED(hr))
        {
            complain("backdrop texture", hr);
            d = {};
            return nullptr;
        }
        d.w   = w;
        d.h   = h;
        d.fmt = fmt;
    }
    D3D11_BOX box{ (UINT)r.x, (UINT)r.y, 0, (UINT)(r.x + r.w), (UINT)(r.y + r.h), 1 };
    b.ctx->CopySubresourceRegion(d.tex.Get(), 0, 0, 0, 0, src, 0, &box);
    cw = d.w;
    ch = d.h;
    return d.srv.Get();
}

// The blend state for a fixed-function blend mode; Normal is
// blend_on.
ID3D11BlendState* blend_for(BlendMode m)
{
    Backend& b = be();
    if (m == BlendMode::Normal || blend_needs_shader(m))
        return b.blend_on.Get();
    ComPtr<ID3D11BlendState>& slot = b.blend_modes[(int)m];
    if (!slot)
    {
        D3D11_BLEND_DESC bd{};
        D3D11_RENDER_TARGET_BLEND_DESC& r = bd.RenderTarget[0];
        r.BlendEnable           = TRUE;
        r.BlendOp               = D3D11_BLEND_OP_ADD;
        r.SrcBlendAlpha         = D3D11_BLEND_ONE;
        r.DestBlendAlpha        = D3D11_BLEND_INV_SRC_ALPHA;
        r.BlendOpAlpha          = D3D11_BLEND_OP_ADD;
        r.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
        BlendFactor ps, pd;
        if (porter_duff(m, ps, pd))
        {
            // The Porter-Duff modes: the same factors for alpha.
            auto f = [](BlendFactor k) {
                switch (k)
                {
                case BlendFactor::Zero:             return D3D11_BLEND_ZERO;
                case BlendFactor::One:              return D3D11_BLEND_ONE;
                case BlendFactor::SrcAlpha:         return D3D11_BLEND_SRC_ALPHA;
                case BlendFactor::OneMinusSrcAlpha: return D3D11_BLEND_INV_SRC_ALPHA;
                case BlendFactor::DstAlpha:         return D3D11_BLEND_DEST_ALPHA;
                default:                            return D3D11_BLEND_INV_DEST_ALPHA;
                }
            };
            r.SrcBlend       = f(ps);
            r.DestBlend      = f(pd);
            r.SrcBlendAlpha  = f(ps);
            r.DestBlendAlpha = f(pd);
        }
        else switch (m)
        {
        case BlendMode::Add:
            r.SrcBlend = D3D11_BLEND_ONE; r.DestBlend = D3D11_BLEND_ONE; r.DestBlendAlpha = D3D11_BLEND_ONE;
            break;
        case BlendMode::Multiply:
            r.SrcBlend = D3D11_BLEND_DEST_COLOR; r.DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
            break;
        case BlendMode::Screen:
            r.SrcBlend = D3D11_BLEND_ONE; r.DestBlend = D3D11_BLEND_INV_SRC_COLOR;
            break;
        default:   // Lighten
            r.SrcBlend = D3D11_BLEND_ONE; r.DestBlend = D3D11_BLEND_ONE; r.BlendOp = D3D11_BLEND_OP_MAX;
            break;
        }
        const HRESULT hr = b.dev->CreateBlendState(&bd, slot.GetAddressOf());
        if (FAILED(hr))
        {
            complain("blend state", hr);
            return b.blend_on.Get();
        }
    }
    return slot.Get();
}

// The sampler a command's Sampler asks for.
ID3D11SamplerState* sampler_for(Sampler s)
{
    Backend& b = be();
    if (s == Sampler::Linear)
        return b.sampler.Get();
    ComPtr<ID3D11SamplerState>& slot = s == Sampler::Nearest ? b.sampler_point : b.sampler_mip;
    if (!slot)
    {
        D3D11_SAMPLER_DESC sd{};
        sd.Filter   = s == Sampler::Nearest ? D3D11_FILTER_MIN_MAG_MIP_POINT : D3D11_FILTER_MIN_MAG_MIP_LINEAR;
        sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
        sd.MaxLOD   = s == Sampler::Nearest ? 0.0f : D3D11_FLOAT32_MAX;
        const HRESULT hr = b.dev->CreateSamplerState(&sd, slot.GetAddressOf());
        if (FAILED(hr))
        {
            complain("sampler", hr);
            return b.sampler.Get();
        }
    }
    return slot.Get();
}

void bind_texture(ID3D11ShaderResourceView* srv)
{
    ID3D11ShaderResourceView* s[1] = { srv };
    be().ctx->PSSetShaderResources(0, 1, s);
}

// The quad an effect pass is drawn with: the whole of a target.
void draw_fx_quad(int w, int h)
{
    Backend& b = be();
    const uint32_t white = 0xFFFFFFFFu;
    const FxVert q[6] = {
        { 0.0f, 0.0f, 0.0f, 0.0f, white },       { (float)w, 0.0f, 1.0f, 0.0f, white },
        { (float)w, (float)h, 1.0f, 1.0f, white }, { (float)w, (float)h, 1.0f, 1.0f, white },
        { 0.0f, (float)h, 0.0f, 1.0f, white },   { 0.0f, 0.0f, 0.0f, 0.0f, white },
    };
    static size_t have = 0;
    if (!b.fx_vbo)
        have = 0;
    if (!ensure_buffer(b.fx_vbo, have, sizeof q, D3D11_BIND_VERTEX_BUFFER))
        return;
    upload(b.fx_vbo.Get(), q, sizeof q);
    const UINT stride = sizeof(FxVert), off = 0;
    ID3D11Buffer* vb[1] = { b.fx_vbo.Get() };
    b.ctx->IASetVertexBuffers(0, 1, vb, &stride, &off);
    b.ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    b.ctx->Draw(6, 0);
}

void full_scissor(int w, int h)
{
    D3D11_RECT r{ 0, 0, w, h };
    be().ctx->RSSetScissorRects(1, &r);
}

void clear(ID3D11RenderTargetView* rtv, float r, float g, float bl, float a)
{
    const float c[4] = { r, g, bl, a };
    be().ctx->ClearRenderTargetView(rtv, c);
}

// P14: only the damage is drawn, so it is cleared first, as begin() would
// have cleared the whole target.
void clear_damage(ID3D11RenderTargetView* screen)
{
    const DrawShared& sh = draw_shared();
    if (!sh.partial || !sh.partial_clear)
        return;
    ComPtr<ID3D11DeviceContext1> cx1;
    if (SUCCEEDED(be().ctx.As(&cx1)))
    {
        const D3D11_RECT r{ (LONG)floorf(sh.damage.x0), (LONG)floorf(sh.damage.y0),
                            (LONG)ceilf(sh.damage.x1), (LONG)ceilf(sh.damage.y1) };
        cx1->ClearView(screen, sh.clear, &r, 1);
    }
}

// Draws the frame into `screen`, the target of pass 0.
void render_into(const DrawList& dl, ID3D11RenderTargetView* screen, int fb_w, int fb_h)
{
    Backend& b = be();
    if (!b.ready || b.lost || !screen || fb_w <= 0 || fb_h <= 0)
        return;
    if (dl.indices().empty())
    {
        // Nothing drawn is still a frame: what was in the damage has gone.
        clear_damage(screen);
        return;
    }

    const std::vector<DrawVert>& vtx = dl.vertices();
    const std::vector<DrawIdx>&  idx = dl.indices();
    if (!ensure_buffer(b.vbo, b.vbo_size, vtx.size() * sizeof(DrawVert), D3D11_BIND_VERTEX_BUFFER) ||
        !ensure_buffer(b.ibo, b.ibo_size, idx.size() * sizeof(DrawIdx), D3D11_BIND_INDEX_BUFFER))
        return;
    upload(b.vbo.Get(), vtx.data(), vtx.size() * sizeof(DrawVert));
    upload(b.ibo.Get(), idx.data(), idx.size() * sizeof(DrawIdx));

    ID3D11DeviceContext* cx = b.ctx.Get();
    cx->IASetInputLayout(b.layout.Get());
    cx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    cx->VSSetShader(b.vs.Get(), nullptr, 0);
    cx->RSSetState(b.raster.Get());
    cx->OMSetDepthStencilState(b.depth_off.Get(), 0);
    ID3D11SamplerState* ss[1] = { b.sampler.Get() };
    cx->PSSetSamplers(0, 1, ss);
    const float blend_factor[4] = { 1, 1, 1, 1 };
    cx->OMSetBlendState(b.blend_on.Get(), blend_factor, 0xFFFFFFFFu);

    const std::vector<DrawPass>& passes = dl.passes();
    free_targets();
    g_stats = FrameStats{};

    // The frame's plan (dil_draw.h): which commands each pass holds, what
    // draws each back and every layer's key -- worked out once, by the damage
    // tracker when it ran, and kept between frames so a frame allocates
    // nothing (as dil_gl.cpp).
    LayerPlan&        plan = layer_plan(dl);
    std::vector<int>& made = plan.made;
    // The depths there are, deepest first (pass_levels()): not every number
    // down from the deepest, which is past 1000 with a detached layer.
    const std::vector<int>& levels = plan.levels;

    const std::vector<DrawCmd>& cmds = dl.commands();

    const std::vector<std::vector<int>>& of_pass = plan.of_pass;
    const std::vector<int>&              back_by = plan.back_by;
    // Which layers are the same as last frame: the same key as dil_gl.cpp's.
    const std::vector<uint64_t>& key = plan.key;
    std::vector<char>&           hit = plan.hit;
    // Last frame's texture for every layer whose key holds, found by
    // what drew it rather than by its number this frame.
    match_layers(dl, key, b.cache, b.targets, hit, made);

    const UINT stride = sizeof(DrawVert), zero = 0;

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

            int   vw = fb_w, vh = fb_h;
            float proj[4];
            bool  stencil_ok = false;   // this pass's target has a stencil
            if (pi == 0)
            {
                set_target(screen);
                proj_of(0.0f, 0.0f, (float)fb_w, (float)fb_h, proj);
                clear_damage(screen);
            }
            else
            {
                // layer.textureSize: a texture of its own size, the box drawn
                // scaled to fill it.
                vw = p.tex_w > 0 ? p.tex_w : (int)(p.box.x1 - p.box.x0 + 0.5f);
                vh = p.tex_h > 0 ? p.tex_h : (int)(p.box.y1 - p.box.y0 + 0.5f);
                const int ti = take_target(vw, vh);
                made[pi] = ti;
                if (ti < 0)
                    continue;
                proj_of(p.box.x0, p.box.y0, p.box.x1, p.box.y1, proj);
                Target& t = b.targets[(size_t)ti];
                // Stencil-then-cover fills count in a stencil of the layer's
                // own, from 0.
                stencil_ok = p.stencil && attach_stencil(t);
                if (stencil_ok)
                {
                    ID3D11RenderTargetView* r[1] = { t.rtv.Get() };
                    cx->OMSetRenderTargets(1, r, t.dsv.Get());
                    cx->ClearDepthStencilView(t.dsv.Get(), D3D11_CLEAR_STENCIL, 1.0f, 0);
                }
                else
                    set_target(t.rtv.Get());
                clear(t.rtv.Get(), 0, 0, 0, 0);
            }
            set_viewport(vw, vh);

            ID3D11Buffer* vb[1] = { b.vbo.Get() };
            cx->IASetVertexBuffers(0, 1, vb, &stride, &zero);
            cx->IASetIndexBuffer(b.ibo.Get(), DXGI_FORMAT_R32_UINT, 0);
            cx->PSSetShader(b.ps[0].Get(), nullptr, 0);
            cx->OMSetBlendState(b.blend_on.Get(), blend_factor, 0xFFFFFFFFu);

            float last_premul = -1.0f, last_r8 = -1.0f;
            bool  consts_set  = false;   // the pass's projection is in the buffer
            Sampler bound_sampler = Sampler::Linear;
            // Bound already, so a run of commands on one texture and one
            // scissor -- most of a screen -- sets neither again (as
            // dil_gl.cpp). `srv_known` is false while what is bound is not
            // what the last ordinary command bound.
            ID3D11ShaderResourceView* bound_srv = nullptr;
            bool                      srv_known = false;
            D3D11_RECT                last_sc{ -1, -1, -1, -1 };
            // Box pixels to target pixels: 1 unless the layer has a texture size of its own.
            const float kx = pi == 0 ? 1.0f : (float)vw / (p.box.x1 - p.box.x0);
            const float ky = pi == 0 ? 1.0f : (float)vh / (p.box.y1 - p.box.y0);

            // This pass's commands only (of_pass, as dil_gl.cpp walks them):
            // every command for every pass was passes x commands a frame.
            for (int ci : of_pass[pi])
            {
                const DrawCmd& cmd = cmds[(size_t)ci];
                if (cmd.elem_count == 0 || cmd.clip.empty())
                    continue;
                // A fill by stencil and cover where there is no stencil would
                // cover its whole box: not drawn at all instead.
                if (cmd.stencil != StencilMode::None && !stencil_ok)
                    continue;

                const float ox = (pi == 0) ? 0.0f : p.box.x0;
                const float oy = (pi == 0) ? 0.0f : p.box.y0;
                // Whole pixels, rounded outward (see dil_gl.cpp).
                float fx0 = floorf((cmd.clip.x0 - ox) * kx);
                float fx1 = ceilf((cmd.clip.x1 - ox) * kx);
                float fy0 = floorf((cmd.clip.y0 - oy) * ky);
                float fy1 = ceilf((cmd.clip.y1 - oy) * ky);
                // P14: the screen's commands only inside the damage.
                if (pi == 0 && draw_shared().partial)
                {
                    const DrawShared& sh = draw_shared();
                    fx0 = fmaxf(fx0, floorf(sh.damage.x0));
                    fx1 = fminf(fx1, ceilf(sh.damage.x1));
                    fy0 = fmaxf(fy0, floorf(sh.damage.y0));
                    fy1 = fminf(fy1, ceilf(sh.damage.y1));
                }
                if (fx1 <= fx0 || fy1 <= fy0)
                    continue;
                D3D11_RECT sc{ (LONG)fx0, (LONG)fy0, (LONG)fx1, (LONG)fy1 };
                if (sc.left != last_sc.left || sc.top != last_sc.top || sc.right != last_sc.right ||
                    sc.bottom != last_sc.bottom)
                {
                    cx->RSSetScissorRects(1, &sc);
                    last_sc = sc;
                }

                ID3D11ShaderResourceView* srv = nullptr;
                float premul = 0.0f, r8 = 0.0f;
                if (cmd.tex_pass >= 0)
                {
                    const int ti = (size_t)cmd.tex_pass < made.size() ? made[(size_t)cmd.tex_pass] : -1;
                    if (ti < 0)
                        continue;
                    srv    = b.targets[(size_t)ti].srv.Get();
                    premul = 1.0f;
                }
                else
                {
                    if (cmd.tex && cmd.tex <= b.textures.size() && b.textures[cmd.tex - 1].srv)
                    {
                        srv = b.textures[cmd.tex - 1].srv.Get();
                        r8  = b.textures[cmd.tex - 1].fmt == Format::R8 ? 1.0f : 0.0f;
                    }
                    else
                        srv = b.white.Get();
                }
                if (cmd.sampler != bound_sampler)
                {
                    ID3D11SamplerState* smp[1] = { sampler_for(cmd.sampler) };
                    cx->PSSetSamplers(0, 1, smp);
                    bound_sampler = cmd.sampler;
                }

                // A layer drawn back with a blend mode that reads the backdrop:
                // the target under it copied, bound second,
                // and the BlendShader drawing the finished pixels, blending off.
                if (cmd.tex_pass >= 0 && blend_needs_shader(cmd.blend))
                {
                    srv_known = false;   // the copy and the two textures below bind their own
                    last_sc   = D3D11_RECT{ -1, -1, -1, -1 };
                    ID3D11PixelShader* bps = variant_ps(Variant::BlendShader);
                    const DrawIdx      q   = dl.indices()[cmd.idx_offset];
                    auto corner = [&](DrawIdx i) {
                        const Vec2 v = vtx[i].pos;
                        return Vec2((v.x - ox) * kx, (v.y - oy) * ky);
                    };
                    ComPtr<ID3D11Resource> src;
                    if (pi == 0)
                        screen->GetResource(src.GetAddressOf());
                    else
                        src = b.targets[(size_t)made[pi]].tex;
                    BackdropRegion br;
                    int cw = 0, ch = 0;
                    ID3D11ShaderResourceView* bsrv = nullptr;
                    if (bps && src &&
                        backdrop_region(corner(q), corner(q + 1), corner(q + 3), (int)fx0, (int)fy0, (int)fx1,
                                        (int)fy1, vw, vh, br))
                    {
                        D3D11_RENDER_TARGET_VIEW_DESC rd{};
                        if (pi == 0)
                            screen->GetDesc(&rd);
                        const DXGI_FORMAT f = pi == 0 ? rd.Format : DXGI_FORMAT_R8G8B8A8_UNORM;
                        bsrv = copy_backdrop(src.Get(), f, br, cw, ch);
                    }
                    if (bsrv)
                    {
                        VariantParams bvp;
                        backdrop_params(cmd.blend, corner(q), corner(q + 1), corner(q + 3), br, cw, ch, false, bvp);
                        cx->PSSetShader(bps, nullptr, 0);
                        set_consts(proj, premul, r8, nullptr, 0, 0, 0.0f, 0.0f, &bvp);
                        consts_set = false;
                        ID3D11ShaderResourceView* two[2] = { srv, bsrv };
                        cx->PSSetShaderResources(0, 2, two);
                        cx->OMSetBlendState(b.blend_off.Get(), blend_factor, 0xFFFFFFFFu);
                        cx->DrawIndexed(cmd.elem_count, cmd.idx_offset, 0);
                        cx->OMSetBlendState(b.blend_on.Get(), blend_factor, 0xFFFFFFFFu);
                        ID3D11ShaderResourceView* none[2] = { nullptr, nullptr };
                        cx->PSSetShaderResources(0, 2, none);
                        cx->PSSetShader(b.ps[0].Get(), nullptr, 0);
                        continue;
                    }
                }

                // A shader variant: its own pixel shader and parameters for this
                // one command, then the main shader and constants again.
                ID3D11PixelShader* vps = cmd.variant != Variant::None ? variant_ps(cmd.variant) : nullptr;
                const VariantParams* vparams =
                    vps && cmd.vparams >= 0 && (size_t)cmd.vparams < dl.variant_params().size()
                        ? &dl.variant_params()[(size_t)cmd.vparams] : nullptr;
                if (vps)
                {
                    cx->PSSetShader(vps, nullptr, 0);
                    set_consts(proj, premul, r8, nullptr, 0, 0, 0.0f, 0.0f, vparams);
                    consts_set = false;   // the next ordinary command writes them again
                }
                else if (!consts_set || premul != last_premul || r8 != last_r8)
                {
                    set_consts(proj, premul, r8, nullptr, 0, 0, 0.0f, 0.0f);
                    last_premul = premul;
                    last_r8     = r8;
                    consts_set  = true;
                }
                if (!srv_known || srv != bound_srv)
                {
                    bind_texture(srv);
                    bound_srv = srv;
                    srv_known = true;
                }
                // A variant's second texture: the layer tagged
                // tex1, at t1; white where there is none.
                const bool t1_bound = vps && cmd.tex1;
                if (t1_bound)
                {
                    const int sp = dl.pass_of(cmd.tex1);
                    ID3D11ShaderResourceView* t1[1] = {
                        sp > 0 && (size_t)sp < made.size() && made[(size_t)sp] >= 0
                            ? b.targets[(size_t)made[(size_t)sp]].srv.Get() : b.white.Get() };
                    cx->PSSetShaderResources(1, 1, t1);
                }
                // layer.blendMode: a blend state for this one command.
                bool blended = cmd.blend != BlendMode::Normal && !blend_needs_shader(cmd.blend);
                if (blended)
                    cx->OMSetBlendState(blend_for(cmd.blend), blend_factor, 0xFFFFFFFFu);
                else if (vps && cmd.variant == Variant::LcdText)
                {
                    ID3D11BlendState* lcd = blend_lcd();
                    if (lcd)
                    {
                        cx->OMSetBlendState(lcd, blend_factor, 0xFFFFFFFFu);
                        blended = true;   // blend_on again after it
                    }
                }
                // Stencil-then-cover (dil_path_stencil.cpp): the counting
                // writes no colour.
                ID3D11DepthStencilState* stencil = stencil_state(cmd.stencil);
                const bool counting = cmd.stencil == StencilMode::FillNonZero || cmd.stencil == StencilMode::FillEvenOdd;
                if (cmd.stencil != StencilMode::None && !stencil)
                    continue;
                if (stencil)
                {
                    cx->OMSetDepthStencilState(stencil, 0);
                    if (counting)
                        cx->OMSetBlendState(blend_no_colour(), blend_factor, 0xFFFFFFFFu);
                }
                cx->DrawIndexed(cmd.elem_count, cmd.idx_offset, 0);
                if (stencil)
                {
                    cx->OMSetDepthStencilState(b.depth_off.Get(), 0);
                    if (counting)
                        cx->OMSetBlendState(b.blend_on.Get(), blend_factor, 0xFFFFFFFFu);
                }
                if (blended)
                    cx->OMSetBlendState(b.blend_on.Get(), blend_factor, 0xFFFFFFFFu);
                if (t1_bound)
                {
                    ID3D11ShaderResourceView* none[1] = { nullptr };
                    cx->PSSetShaderResources(1, 1, none);
                }
                if (vps)
                    cx->PSSetShader(b.ps[0].Get(), nullptr, 0);
            }
            if (bound_sampler != Sampler::Linear)
            {
                ID3D11SamplerState* smp[1] = { b.sampler.Get() };
                cx->PSSetSamplers(0, 1, smp);
            }
        }

        if (level == 0)
            continue;

        // The effects on the layers just finished: each layer's own command
        // drawing it back (back_by), not every command at every level -- a
        // ShaderEffectSource's layer is 1000 levels deep (begin_layer), and
        // each of those levels walked the whole list.
        for (size_t lp = 1; lp < passes.size(); ++lp)
        {
            if (passes[lp].depth != level || back_by[lp] < 0)
                continue;
            const DrawCmd& cmd = cmds[(size_t)back_by[lp]];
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
            ID3D11PixelShader* pr = fx.kind == EffectKind::Custom ? custom_ps(dl.shader(fx.program))
                                                                  : effect_ps(fx.kind);
            if (!pr)
                continue;

            const int tw = b.targets[(size_t)si].w;
            const int th = b.targets[(size_t)si].h;

            cx->OMSetBlendState(b.blend_off.Get(), blend_factor, 0xFFFFFFFFu);
            ID3D11Buffer* fvb[1] = { b.fx_vbo.Get() };
            (void)fvb;

            // A ShaderEffect's numbers and own textures.
            const CustomEffect* ce = fx.kind == EffectKind::Custom && fx.custom >= 0 &&
                                             (size_t)fx.custom < dl.customs().size()
                                         ? &dl.customs()[(size_t)fx.custom] : nullptr;
            auto into = [&](int ti, ID3D11PixelShader* ps) {
                const int w = b.targets[(size_t)ti].w;
                const int h = b.targets[(size_t)ti].h;
                float m[4];
                proj_of(0.0f, 0.0f, (float)w, (float)h, m);
                set_target(b.targets[(size_t)ti].rtv.Get());
                clear(b.targets[(size_t)ti].rtv.Get(), 0, 0, 0, 0);
                set_viewport(w, h);
                full_scissor(w, h);
                cx->PSSetShader(ps, nullptr, 0);
                set_consts(m, 0.0f, 0.0f, &fx, w, h, 0.0f, 0.0f, nullptr, ce);
            };
            auto restore_blend = [&]() { cx->OMSetBlendState(b.blend_on.Get(), blend_factor, 0xFFFFFFFFu); };

            int result = -1;

            if (fx.kind == EffectKind::Blur || fx.kind == EffectKind::Shadow)
            {
                ID3D11PixelShader* blur = effect_ps(EffectKind::Blur);
                if (!blur)
                {
                    restore_blend();
                    continue;
                }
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
                    float m[4];
                    proj_of(0.0f, 0.0f, (float)dw, (float)dh, m);
                    set_target(b.targets[(size_t)d].rtv.Get());
                    clear(b.targets[(size_t)d].rtv.Get(), 0, 0, 0, 0);
                    set_viewport(dw, dh);
                    full_scissor(dw, dh);
                    cx->PSSetShader(blur, nullptr, 0);
                    set_consts(m, 0.0f, 0.0f, &copy, dw, dh, 0.0f, 0.0f);
                    bind_texture(b.targets[(size_t)src].srv.Get());
                    draw_fx_quad(dw, dh);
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
                {
                    restore_blend();
                    continue;
                }

                EffectParams b1 = fx;
                b1.kind   = EffectKind::Blur;
                b1.radius = fx.radius / k;

                auto blur_pass = [&](int to, int from, float sx, float sy) {
                    float m[4];
                    proj_of(0.0f, 0.0f, (float)bw, (float)bh, m);
                    set_target(b.targets[(size_t)to].rtv.Get());
                    clear(b.targets[(size_t)to].rtv.Get(), 0, 0, 0, 0);
                    set_viewport(bw, bh);
                    full_scissor(bw, bh);
                    cx->PSSetShader(blur, nullptr, 0);
                    set_consts(m, 0.0f, 0.0f, &b1, bw, bh, sx, sy);
                    bind_texture(b.targets[(size_t)from].srv.Get());
                    draw_fx_quad(bw, bh);
                };
                blur_pass(across, src, (half ? 2.0f : 1.0f) / (float)sw, 0.0f);
                blur_pass(down, across, 0.0f, 1.0f / (float)bh);

                if (fx.kind == EffectKind::Blur)
                {
                    result = down;
                }
                else
                {
                    const int out = take_target(tw, th);
                    if (out < 0)
                    {
                        restore_blend();
                        continue;
                    }
                    into(out, pr);
                    bind_texture(b.targets[(size_t)down].srv.Get());
                    draw_fx_quad(tw, th);

                    // The layer itself over it, premultiplied onto premultiplied.
                    restore_blend();
                    float m[4];
                    proj_of(0.0f, 0.0f, (float)tw, (float)th, m);
                    cx->PSSetShader(b.ps[0].Get(), nullptr, 0);
                    set_consts(m, 1.0f, 0.0f, nullptr, 0, 0, 0.0f, 0.0f);
                    bind_texture(b.targets[(size_t)si].srv.Get());
                    draw_fx_quad(tw, th);
                    result = out;
                }
            }
            else
            {
                const int out = take_target(tw, th);
                if (out < 0)
                {
                    restore_blend();
                    continue;
                }
                into(out, pr);
                bind_texture(b.targets[(size_t)si].srv.Get());
                // Its own textures at t1..t3: an Image's picture, or the layer
                // its item was drawn into; white where there is none.
                // Its vertex stage over its mesh, when it has one.
                ID3D11VertexShader* cvs = ce && ce->vertex >= 0 ? custom_vs(dl.shader(ce->vertex)) : nullptr;
                if (ce)
                {
                    ID3D11ShaderResourceView* ex[3] = {};
                    for (int k = 0; k < 3; ++k)
                    {
                        ex[k] = b.white.Get();
                        if (ce->tex[k] && ce->tex[k] <= b.textures.size() && b.textures[ce->tex[k] - 1].srv)
                            ex[k] = b.textures[ce->tex[k] - 1].srv.Get();
                        else if (ce->key[k])
                        {
                            const int sp = dl.pass_of(ce->key[k]);
                            if (sp > 0 && (size_t)sp < made.size() && made[(size_t)sp] >= 0)
                                ex[k] = b.targets[(size_t)made[(size_t)sp]].srv.Get();
                        }
                    }
                    cx->PSSetShaderResources(1, 3, ex);
                }
                if (cvs)
                {
                    // dil_Matrix: dp to clip space over the target, y down, column-major as GL's.
                    float m[16] = { 2.0f / (float)tw, 0, 0, 0, 0, -2.0f / (float)th, 0, 0,
                                    0, 0, 0, 0, -1.0f, 1.0f, 0, 1.0f };
                    scale_columns_dp(m, ce->dp);
                    static size_t have_cb = 0;
                    if (!b.cb_vs)
                        have_cb = 0;
                    if (ensure_buffer(b.cb_vs, have_cb, sizeof m, D3D11_BIND_CONSTANT_BUFFER))
                    {
                        upload(b.cb_vs.Get(), m, sizeof m);
                        ID3D11Buffer* cbs[1] = { b.cb_vs.Get() };
                        cx->VSSetConstantBuffers(1, 1, cbs);
                    }
                    std::vector<float> mesh;
                    effect_mesh(*ce, tw, th, mesh);
                    std::vector<FxVert> vtx_mesh(mesh.size() / 4);
                    for (size_t q = 0; q < vtx_mesh.size(); ++q)
                        vtx_mesh[q] = FxVert{ mesh[q * 4], mesh[q * 4 + 1], mesh[q * 4 + 2], mesh[q * 4 + 3], 0xFFFFFFFFu };
                    if (!b.mesh_vbo)
                        b.mesh_size = 0;
                    if (ensure_buffer(b.mesh_vbo, b.mesh_size, vtx_mesh.size() * sizeof(FxVert), D3D11_BIND_VERTEX_BUFFER))
                    {
                        upload(b.mesh_vbo.Get(), vtx_mesh.data(), vtx_mesh.size() * sizeof(FxVert));
                        const UINT st = sizeof(FxVert), off = 0;
                        ID3D11Buffer* vb[1] = { b.mesh_vbo.Get() };
                        cx->IASetVertexBuffers(0, 1, vb, &st, &off);
                        cx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
                        cx->VSSetShader(cvs, nullptr, 0);
                        cx->Draw((UINT)vtx_mesh.size(), 0);
                        cx->VSSetShader(b.vs.Get(), nullptr, 0);
                    }
                }
                else
                    draw_fx_quad(tw, th);
                if (ce)
                {
                    ID3D11ShaderResourceView* none[3] = {};
                    cx->PSSetShaderResources(1, 3, none);
                }
                result = out;
            }

            made[(size_t)cmd.tex_pass] = result;
            ++g_stats.effect_passes;
            restore_blend();
            // The next pass draws from the frame's own buffers again.
            ID3D11Buffer* vb[1] = { b.vbo.Get() };
            cx->IASetVertexBuffers(0, 1, vb, &stride, &zero);
            cx->IASetIndexBuffer(b.ibo.Get(), DXGI_FORMAT_R32_UINT, 0);
        }

        // layer.mipmap: the finished texture copied into one
        // with a mip chain, which is then made, before the level above draws
        // it back. A cached one has them already.
        for (size_t pi = 1; pi < passes.size(); ++pi)
        {
            if (passes[pi].depth != level || !passes[pi].mipmap || hit[pi] || made[pi] < 0)
                continue;
            const int src = made[pi];
            const int dst = take_target(b.targets[(size_t)src].w, b.targets[(size_t)src].h, true);
            if (dst < 0)
                continue;
            set_target(nullptr);
            cx->CopySubresourceRegion(b.targets[(size_t)dst].tex.Get(), 0, 0, 0, 0,
                                      b.targets[(size_t)src].tex.Get(), 0, nullptr);
            cx->GenerateMips(b.targets[(size_t)dst].srv.Get());
            made[pi] = dst;
        }
    }

    for (size_t pi = 1; pi < passes.size(); ++pi)
    {
        if (hit[pi] || made[pi] < 0)
            continue;
        b.cache[pi].key    = key[pi];
        b.cache[pi].target = made[pi];
        b.targets[(size_t)made[pi]].held = true;
    }
    trim_targets();

    // Nothing left bound that a later draw might sample as its own target.
    bind_texture(nullptr);
    set_target(screen);
}

} // namespace

void render(const DrawList& dl, int fb_w, int fb_h)
{
    run_before_render();   // the atlas's pending rows (font::flush_uploads)
    Backend& b = be();
    render_into(dl, b.screen_rtv, fb_w, fb_h);
}

bool render_to_rgba(const DrawList& dl, int w, int h, std::vector<uint8_t>& rgba)
{
    run_before_render();   // the atlas's pending rows (font::flush_uploads)
    Backend& b = be();
    rgba.clear();
    if (!b.ready || b.lost || w <= 0 || h <= 0 || w > 8192 || h > 8192)
        return false;

    D3D11_TEXTURE2D_DESC d{};
    d.Width = (UINT)w;
    d.Height = (UINT)h;
    d.MipLevels = d.ArraySize = 1;
    d.Format           = DXGI_FORMAT_R8G8B8A8_UNORM;
    d.SampleDesc.Count = 1;
    d.Usage            = D3D11_USAGE_DEFAULT;
    d.BindFlags        = D3D11_BIND_RENDER_TARGET;
    ComPtr<ID3D11Texture2D>        tex;
    ComPtr<ID3D11RenderTargetView> rtv;
    if (FAILED(b.dev->CreateTexture2D(&d, nullptr, tex.GetAddressOf())) ||
        FAILED(b.dev->CreateRenderTargetView(tex.Get(), nullptr, rtv.GetAddressOf())))
        return false;
    clear(rtv.Get(), 0, 0, 0, 0);
    set_viewport(w, h);
    render_into(dl, rtv.Get(), w, h);

    d.Usage          = D3D11_USAGE_STAGING;
    d.BindFlags      = 0;
    d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    ComPtr<ID3D11Texture2D> stage;
    if (FAILED(b.dev->CreateTexture2D(&d, nullptr, stage.GetAddressOf())))
        return false;
    b.ctx->CopyResource(stage.Get(), tex.Get());
    D3D11_MAPPED_SUBRESOURCE m{};
    if (FAILED(b.ctx->Map(stage.Get(), 0, D3D11_MAP_READ, 0, &m)))
        return false;
    rgba.resize((size_t)w * (size_t)h * 4);
    for (int y = 0; y < h; ++y)
    {
        const uint8_t* src = (const uint8_t*)m.pData + (size_t)y * m.RowPitch;
        uint8_t*       dst = &rgba[(size_t)y * (size_t)w * 4];
        for (int x = 0; x < w; ++x)
        {
            // DIL draws premultiplied; the caller wants straight alpha.
            const uint8_t a = src[x * 4 + 3];
            if (a == 0)
            {
                dst[x * 4] = dst[x * 4 + 1] = dst[x * 4 + 2] = dst[x * 4 + 3] = 0;
                continue;
            }
            for (int c = 0; c < 3; ++c)
            {
                const int v    = (src[x * 4 + c] * 255 + a / 2) / a;
                dst[x * 4 + c] = (uint8_t)(v > 255 ? 255 : v);
            }
            dst[x * 4 + 3] = a;
        }
    }
    b.ctx->Unmap(stage.Get(), 0);
    return true;
}

//-----------------------------------------------------------------------------
// Windows
//-----------------------------------------------------------------------------

namespace {

bool make_swap(WindowTarget* t)
{
    Backend& b = be();
    t->presented = 0;   // new buffers: their pixels are unknown (P14)
    DXGI_SWAP_CHAIN_DESC1 d{};
    d.Width       = (UINT)(t->w > 0 ? t->w : 1);
    d.Height      = (UINT)(t->h > 0 ? t->h : 1);
    d.Format      = DXGI_FORMAT_B8G8R8A8_UNORM;
    d.SampleDesc.Count = 1;
    d.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    d.BufferCount = 2;
    d.Scaling     = DXGI_SCALING_NONE;
    // Sequential, not discard: a back buffer keeps what it was last drawn
    // with, which is what lets a frame redraw only what changed (P14).
    d.SwapEffect  = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
    d.AlphaMode   = DXGI_ALPHA_MODE_IGNORE;
    if (t->transparent)
    {
        // DIL draws premultiplied, which is what DWM composes. A composition
        // swap chain stretches (it has no NONE), at the window's size anyway.
        d.Scaling   = DXGI_SCALING_STRETCH;
        d.AlphaMode = DXGI_ALPHA_MODE_PREMULTIPLIED;
        t->release_swap();
        HRESULT hr  = b.factory->CreateSwapChainForComposition(b.dev.Get(), &d, nullptr, t->swap.GetAddressOf());
        if (FAILED(hr))
        {
            complain("CreateSwapChainForComposition", hr);
            return false;
        }
        // Made again with the device: the old one's target still holds the
        // window, which takes only one.
        t->comp_visual.Reset();
        t->comp_target.Reset();
        // The composition device: the backend's, shared, made with the first
        // window that needs one (and again with the device: drop_all()).
        if (!b.comp)
        {
            ComPtr<IDXGIDevice> dxgi;
            hr = b.dev.As(&dxgi);
            if (SUCCEEDED(hr))
                hr = DCompositionCreateDevice(dxgi.Get(), IID_PPV_ARGS(b.comp.ReleaseAndGetAddressOf()));
        }
        if (SUCCEEDED(hr))
            hr = b.comp->CreateTargetForHwnd(t->hwnd, TRUE, t->comp_target.GetAddressOf());
        if (SUCCEEDED(hr))
            hr = b.comp->CreateVisual(t->comp_visual.GetAddressOf());
        if (SUCCEEDED(hr))
            hr = t->comp_visual->SetContent(t->swap.Get());
        if (SUCCEEDED(hr))
            hr = t->comp_target->SetRoot(t->comp_visual.Get());
        if (SUCCEEDED(hr))
            hr = b.comp->Commit();
        if (FAILED(hr))
        {
            complain("DirectComposition", hr);
            t->comp_visual.Reset();
            t->comp_target.Reset();
            t->swap.Reset();
            return false;
        }
        return true;
    }
    t->release_swap();
    // The main window's (the one that paces the loop) says when the display
    // can take a frame, where the system takes the flag (DIL_NO_WAITABLE=1:
    // not asked). Two frames in flight at most, not one, as measured on a 180
    // Hz display (tools/dil-pacing/win_vsync_probe.cpp, 2026-12-22):
    //   paced inside Present (no flag): shown 4 periods after it began, even;
    //   latency 2: shown 2 periods after, even up to a frame that takes the
    //     whole period;
    //   latency 1: 1 period after, but only while a frame takes under ~60%
    //     of the period -- past that every other frame misses its refresh
    //     (14-39% of frames a period off), which is what made an app's
    //     elastic scroll bumpy when this was first tried with 1.
    // DIL_FRAME_LATENCY=1 asks for 1 all the same (a display slow enough for
    // the app's frames).
    static const bool waitable_ok = getenv("DIL_NO_WAITABLE") == nullptr;
    static const UINT frame_latency =
        getenv("DIL_FRAME_LATENCY") && atoi(getenv("DIL_FRAME_LATENCY")) == 1 ? 1u : 2u;
    HRESULT hr = E_FAIL;
    t->swap_flags = 0;
    if (t->vsync && waitable_ok)
    {
        d.Flags = DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT;
        hr = b.factory->CreateSwapChainForHwnd(b.dev.Get(), t->hwnd, &d, nullptr, nullptr, t->swap.GetAddressOf());
        if (SUCCEEDED(hr))
        {
            t->swap_flags = d.Flags;
            ComPtr<IDXGISwapChain2> s2;
            if (SUCCEEDED(t->swap.As(&s2)) && SUCCEEDED(s2->SetMaximumFrameLatency(frame_latency)))
            {
                t->frame_wait    = s2->GetFrameLatencyWaitableObject();
                t->frame_latency = frame_latency;
            }
        }
        else
            d.Flags = 0;
    }
    if (FAILED(hr))
        hr = b.factory->CreateSwapChainForHwnd(b.dev.Get(), t->hwnd, &d, nullptr, nullptr, t->swap.GetAddressOf());
    if (FAILED(hr))
    {
        complain("CreateSwapChainForHwnd", hr);
        return false;
    }
    b.factory->MakeWindowAssociation(t->hwnd, DXGI_MWA_NO_ALT_ENTER | DXGI_MWA_NO_WINDOW_CHANGES);
    return true;
}

bool make_rtv(WindowTarget* t)
{
    Backend& b = be();
    t->rtv.Reset();
    ComPtr<ID3D11Texture2D> back;
    HRESULT hr = t->swap->GetBuffer(0, IID_PPV_ARGS(back.GetAddressOf()));
    if (SUCCEEDED(hr))
        hr = b.dev->CreateRenderTargetView(back.Get(), nullptr, t->rtv.GetAddressOf());
    if (FAILED(hr))
    {
        complain("back buffer", hr);
        return false;
    }
    return true;
}


DWORD WINAPI early_main(void*)
{
    t_early_thread = true;
    const double t0 = clock_ms();
    g_early_ok      = make_device(g_force_warp, g_early_info);
    if (g_early_ok)
        g_early_state = make_state();
    g_early_made_ms = clock_ms() - t0;
    g_early_done.store(true, std::memory_order_release);
    if (g_early_ready)
        g_early_ready();
    return 0;
}

} // namespace

void start_device(bool force_warp, bool lazy, void (*ready)())
{
    if (g_early_thread || be_raw().dev)
        return;
    g_force_warp       = force_warp;
    g_early_lazy       = lazy;
    g_early_ready      = ready;
    g_early_started_ms = clock_ms();
    g_early_pending.store(true, std::memory_order_release);
    g_early_thread = ::CreateThread(nullptr, 0, &early_main, nullptr, 0, nullptr);
    if (!g_early_thread)
        g_early_pending.store(false, std::memory_order_release);   // made where it is asked for, then
}

const char* device_text() { return g_info.text; }

bool device_pending()
{
    // Made (g_early_done) counts as not pending: what asks for the device next
    // (be()) joins the thread, which has only its return left to run.
    return g_early_pending.load(std::memory_order_acquire) && !g_early_done.load(std::memory_order_acquire) &&
           ::WaitForSingleObject(g_early_thread, 0) == WAIT_TIMEOUT;
}

const char* start_note()
{
    static char text[160];
    if (!g_early_thread)
        return "";
    snprintf(text, sizeof text, "device made on a thread in %.1f ms; the window's thread waited %.1f ms for it",
             g_early_made_ms, g_early_waited_ms);
    return text;
}

WindowTarget* create_main(HWND hwnd, bool force_warp, bool vsync, DeviceInfo& info)
{
    const bool early = g_early_thread && force_warp == g_force_warp;
    g_force_warp     = force_warp;
    WindowTarget* t  = new WindowTarget();
    t->hwnd  = hwnd;
    t->vsync = vsync;
    RECT rc{};
    ::GetClientRect(hwnd, &rc);
    t->w = rc.right - rc.left;
    t->h = rc.bottom - rc.top;
    if (early && g_early_lazy)
    {
        // Not waited for: its swap chain and the rest at its first begin(),
        // when the device made on the thread is most likely there.
        g_windows.push_back(t);
        snprintf(info.text, sizeof info.text, "Direct3D 11");
        return t;
    }
    be();   // (the thread, when one is making the device)
    if (early && g_early_ok)
        info = g_early_info;
    else if (!make_device(force_warp, info))
    {
        delete t;
        return nullptr;
    }
    g_info = info;
    if (!make_swap(t) || !make_rtv(t))
    {
        delete t;
        return nullptr;
    }
    g_windows.push_back(t);
    if (!init())
    {
        destroy(t);
        return nullptr;
    }
    // Textures asked for while the device was made on its thread: made now.
    // (ready_be() does it on the lazy path; here init() came first, and they
    // stayed without a texture for good.)
    make_waiting(be());
    return t;
}

WindowTarget* create_secondary(HWND hwnd, bool transparent)
{
    // The device still being made on the thread (start_device): not waited
    // for here -- a Window built by the app's first frame would hold that
    // frame up for it. Its swap chain is made at its first begin().
    const bool early = g_early_pending.load(std::memory_order_acquire) && g_early_lazy;
    if (!early && !be().dev)
        return nullptr;
    WindowTarget* t = new WindowTarget();
    t->hwnd        = hwnd;
    t->vsync       = false;
    t->transparent = transparent;
    RECT rc{};
    ::GetClientRect(hwnd, &rc);
    t->w = rc.right - rc.left;
    t->h = rc.bottom - rc.top;
    if (early)
    {
        g_windows.push_back(t);
        return t;
    }
    if (!make_swap(t) || !make_rtv(t))
    {
        delete t;
        return nullptr;
    }
    g_windows.push_back(t);
    return t;
}

void destroy(WindowTarget* t)
{
    if (!t)
        return;
    for (size_t i = 0; i < g_windows.size(); ++i)
        if (g_windows[i] == t)
        {
            g_windows.erase(g_windows.begin() + (std::ptrdiff_t)i);
            break;
        }
    delete t;
    if (g_windows.empty())
    {
        // The whole backend goes with the last window -- through
        // graphics_lost(), not a plain reset: lost() moves the generation on,
        // so a TextureId kept from this device can never pass for one of the
        // next device's, and the atlas and the images know to upload again.
        ::dil::graphics_lost();
    }
}

// Between begin() and present(): the frame holds raw pointers to the swap chain's
// target view, and WM_SIZE (a SetWindowPos from the app, e.g. going full screen)
// arrives synchronously in the middle of it.
static bool g_in_frame = false;

void resize(WindowTarget* t, int w, int h)
{
    if (!t || !t->swap || w <= 0 || h <= 0 || (w == t->w && h == t->h))
        return;
    // ResizeBuffers would free the view the frame is drawing into (a null-view crash
    // inside d3d11.dll on the next OMSetRenderTargets): the next begin() does it.
    if (g_in_frame)
        return;
    t->rtv.Reset();
    be().ctx->OMSetRenderTargets(0, nullptr, nullptr);
    const HRESULT hr = t->swap->ResizeBuffers(0, (UINT)w, (UINT)h, DXGI_FORMAT_UNKNOWN, t->swap_flags);
    if (FAILED(hr))
    {
        // The old size stays recorded, so the next begin() sees a mismatch and
        // tries again; committing the new one here left the window with no
        // view and no path back to one.
        complain("ResizeBuffers", hr);
        make_rtv(t);   // the swap chain still has its old buffers
        return;
    }
    t->w = w;
    t->h = h;
    t->presented = 0;   // new buffers: their pixels are unknown (P14)
    make_rtv(t);
}

int buffer_age(WindowTarget* t)
{
    if (!t || !t->swap || be().lost)
        return 0;
    // A device removed since the last Present (a driver reset found by no
    // Present yet): the next begin() makes everything again and clears, so
    // nothing of the old frame is kept -- an age of 2 here had the frame draw
    // only what changed onto the cleared buffer, the rest left background
    // until something else changed.
    if (!be().dev || FAILED(be().dev->GetDeviceRemovedReason()))
        return 0;
    return t->presented >= 2 ? 2 : 0;
}

// The device went away: throw it and every swap chain out, make them again.
static bool recover()
{
    Backend& b = be();
    ::dil::log_warning("dil", "Direct3D 11 device lost; making it again");
    std::vector<WindowTarget*> wins = g_windows;
    for (WindowTarget* t : wins)
    {
        t->rtv.Reset();
        t->comp_visual.Reset();
        t->comp_target.Reset();
        t->release_swap();
    }
    // Every texture DIL uploaded is gone with the device.
    ::dil::graphics_lost();
    drop_all();
    b.dev.Reset();
    DeviceInfo info;
    if (!make_device(g_force_warp, info))
        return false;
    g_info = info;   // (the adapter may be another one now)
    // Made again in software though hardware was wanted: looked for again for
    // a while (begin), since what took it away is most likely passing.
    g_hw_probes_left = g_warp_fallback ? kHwProbes : 0;
    g_hw_probe_at_ms = clock_ms() + kHwProbeEveryMs;
    for (WindowTarget* t : wins)
        if (!make_swap(t) || !make_rtv(t))
            return false;
    return init();
}

bool begin(WindowTarget* t, int w, int h, float r, float g, float bl, bool keep)
{
    Backend& b = be();
    g_in_frame = false;
    if (!t || w <= 0 || h <= 0)
        return false;
    // In software since a recovery found no hardware: is it back? (g_warp_fallback)
    if (g_hw_probes_left > 0 && clock_ms() >= g_hw_probe_at_ms)
    {
        --g_hw_probes_left;
        g_hw_probe_at_ms = clock_ms() + kHwProbeEveryMs;
        leave_warp_if_possible();
    }
    if (!b.dev || b.lost || (b.dev && FAILED(b.dev->GetDeviceRemovedReason())))
    {
        if (!recover())
            return false;
    }
    // The main window's first frame, its device made on the thread (start_device).
    if (!ready_be().ready)
        return false;
    // No swap chain: recover() could not make this window's again (its device
    // was back, its window not yet ready). Tried again here, not left for good.
    if (!t->swap && (!make_swap(t) || !make_rtv(t)))
        return false;
    if (t->w != w || t->h != h)
        resize(t, w, h);
    if (!t->rtv)
        make_rtv(t);   // failed last frame (resize, or recover): another try
    if (!t->rtv)
        return false;
    b.screen_rtv = t->rtv.Get();
    b.screen_w   = w;
    b.screen_h   = h;
    set_target(t->rtv.Get());
    set_viewport(w, h);
    full_scissor(w, h);
    if (keep && t->presented >= 2)
        ;   // last frame's pixels stay; the damage is cleared as it is drawn (P14)
    else if (t->transparent)
        clear(t->rtv.Get(), 0.0f, 0.0f, 0.0f, 0.0f);
    else
        clear(t->rtv.Get(), r, g, bl, 1.0f);
    g_in_frame = true;
    return true;
}

bool present(WindowTarget* t, const ClipRect* dirty, int sync)
{
    Backend& b = be();
    g_in_frame = false;
    if (!t || !t->swap)
        return false;
    // (DXGI holds a frame for four refreshes at most.)
    const UINT interval = sync < 0 ? (t->vsync ? 1u : 0u) : (UINT)(sync > 4 ? 4 : sync);
    // The frames this window may still put in flight, counted before the
    // present. Every present takes one "the display can take a frame" off the
    // handle -- the one a wait took (frame_token) or, for a frame nobody waited
    // for (the token was an earlier frame's, or the host did not wait), one
    // taken here if there is one. What is left on the handle past what the
    // chain allows is taken off too: after a pause the handle holds as many as
    // the chain allows *and* a token may be held over, and with nothing
    // counting them a pause in an animation was followed by four or five
    // frames inside two milliseconds, each a refresh's worth of nothing
    // (an app's elastic scroll, 2026-12-22). One frame more than was waited
    // for is the most that follows now: the one that puts the loop a frame
    // ahead again.
    if (t->frame_wait)
    {
        UINT have = t->frame_token ? 1u : 0u;
        while (have < t->frame_latency + 1 && ::WaitForSingleObject(t->frame_wait, 0) == WAIT_OBJECT_0)
            ++have;
        // (One is this present's; of the rest, one may stand for the next frame.)
        t->frame_token = have >= 2 && t->frame_latency >= 2;
    }
    HRESULT hr;
    if (dirty && !dirty->empty() && t->presented >= 2)
    {
        // Only this part changed: DWM composes no more of it than that.
        RECT r{ (LONG)floorf(dirty->x0), (LONG)floorf(dirty->y0), (LONG)ceilf(dirty->x1), (LONG)ceilf(dirty->y1) };
        r.left   = r.left < 0 ? 0 : r.left;
        r.top    = r.top < 0 ? 0 : r.top;
        r.right  = r.right > t->w ? t->w : r.right;
        r.bottom = r.bottom > t->h ? t->h : r.bottom;
        DXGI_PRESENT_PARAMETERS pp{};
        pp.DirtyRectsCount = 1;
        pp.pDirtyRects     = &r;
        // (Nothing left of it inside the target: the whole frame, then.)
        if (r.right > r.left && r.bottom > r.top)
            hr = t->swap->Present1(interval, 0, &pp);
        else
            hr = t->swap->Present(interval, 0);
    }
    else
        hr = t->swap->Present(interval, 0);
    if (SUCCEEDED(hr) && hr != DXGI_STATUS_OCCLUDED)
        ++t->presented;
    // Nothing takes this window's frames (the screen locked, the display
    // off): the present came straight back, having waited for nothing and
    // shown nothing. Which buffer holds what is no longer known, so the next
    // frames are drawn whole; and the host is told (occluded()), to hold its
    // frames itself -- with an animation running the loop otherwise built and
    // presented without a pause, a core for as long as the screen was locked.
    t->occluded = hr == DXGI_STATUS_OCCLUDED;
    if (t->occluded)
        t->presented = 0;
    // (A present that failed showed nothing: no frame of the next is spoken for.)
    if (FAILED(hr) || t->occluded)
        t->frame_token = false;
    if (hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET)
    {
        b.lost = true;
        return false;
    }
    if (FAILED(hr) && hr != DXGI_STATUS_OCCLUDED)
    {
        complain("Present", hr);
        return false;
    }
    return true;
}

// Between render() and present() only: after present() the back buffer is
// the other one of the rotation, two frames old, so a read then sees that. Both hosts read in that window (--shot, the
// preview's save_bmp); a call outside it is warned about rather than trusted.
bool read(WindowTarget* t, int x, int y, int w, int h, std::vector<uint8_t>& rgb)
{
    Backend& b = be();
    if (!t || !t->swap || w <= 0 || h <= 0 || x < 0 || y < 0 || x + w > t->w || y + h > t->h)
        return false;
    if (!g_in_frame)
        ::dil::log_warning("dil", "d3d11::read() outside a frame: the presented buffer's pixels are undefined");
    ComPtr<ID3D11Texture2D> back;
    if (FAILED(t->swap->GetBuffer(0, IID_PPV_ARGS(back.GetAddressOf()))))
        return false;
    D3D11_TEXTURE2D_DESC d{};
    back->GetDesc(&d);
    d.Usage          = D3D11_USAGE_STAGING;
    d.BindFlags      = 0;
    d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    d.MiscFlags      = 0;
    ComPtr<ID3D11Texture2D> stage;
    if (FAILED(b.dev->CreateTexture2D(&d, nullptr, stage.GetAddressOf())))
        return false;
    b.ctx->CopyResource(stage.Get(), back.Get());
    D3D11_MAPPED_SUBRESOURCE m{};
    if (FAILED(b.ctx->Map(stage.Get(), 0, D3D11_MAP_READ, 0, &m)))
        return false;
    rgb.resize((size_t)w * (size_t)h * 3);
    for (int row = 0; row < h; ++row)
    {
        const uint8_t* src = (const uint8_t*)m.pData + (size_t)(y + row) * m.RowPitch + (size_t)x * 4;
        uint8_t*       dst = &rgb[(size_t)row * (size_t)w * 3];
        for (int col = 0; col < w; ++col)
        {
            dst[col * 3 + 0] = src[col * 4 + 2];   // BGRA -> RGB
            dst[col * 3 + 1] = src[col * 4 + 1];
            dst[col * 3 + 2] = src[col * 4 + 0];
        }
    }
    b.ctx->Unmap(stage.Get(), 0);
    return true;
}

void simulate_loss()
{
    // What a driver reset does to the app: the next Present reports it.
    be().lost = true;
}

void* frame_wait_handle(WindowTarget* t)
{
    return t && t->swap && !t->frame_token ? (void*)t->frame_wait : nullptr;
}

bool occluded(WindowTarget* t) { return t && t->occluded; }

void frame_waited(WindowTarget* t)
{
    if (t && t->frame_wait)
        t->frame_token = true;
}

void display_changed()
{
    if (device_pending())
        return;
    be();   // (the thread that made the device, if it has only its return left)
    leave_warp_if_possible();
}

void register_shader(const char* glsl_source, const unsigned char* bytecode, unsigned size)
{
    // A component registers every time one is made; once is enough.
    const std::string key = glsl_source ? glsl_source : "";
    for (const CustomShader& r : registry())
        if (r.glsl == key)
            return;
    CustomShader c;
    c.glsl = key;
    c.code.assign(bytecode, bytecode + size);
    registry().push_back(std::move(c));
}

} // namespace d3d11
} // namespace gpu
} // namespace dil

#endif // DIL_HAVE_D3D11
