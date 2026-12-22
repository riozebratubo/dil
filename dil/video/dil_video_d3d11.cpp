// dil::video's hardware route on Windows: D3D11VA on a device of the decoders'
// own, on the renderer's adapter, and the driver's video processor to put each
// decoded frame into a texture the renderer's device opens. No frame passes
// through the CPU. The video processor also does the colour conversion, the
// rotation and, for HDR, the tone mapping.
//
// Why not the renderer's own device: the decoders' work then went through the
// device the frames are drawn with, and a frame waited for it -- 95-160 ms
// around each video shown, while the keys pressed meanwhile piled up and then
// all moved at once (an app, 2026-11-21). Now the decoding thread does
// the conversion too (hw_convert), into a shared texture with a keyed mutex,
// and the frame thread only copies that on the GPU (hw_present_shared).

#include "dil/video/dil_video_player.h"

#include "dil/render/dil_gpu.h"
#include "dil/runtime/dil_log.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <d3d11_1.h>
#include <dxgi1_6.h>
#include <wrl/client.h>

extern "C" {
#include <libavutil/hwcontext.h>
#include <libavutil/hwcontext_d3d11va.h>
}

#include <atomic>
#include <mutex>
#include <unordered_map>
#include <vector>

using Microsoft::WRL::ComPtr;

namespace dil {
namespace video {

namespace {

// Two locks (2026-12-17): the frame thread notes the renderer's device under
// g_note_mu, which is only ever held for that; making the decoders' device
// (D3D11CreateDevice, av_hwdevice_ctx_init: 100-400 ms the first time, more
// under load) is under g_make_mu, on a decoding thread. With one lock the frame
// thread waited out the making (an app's set_warm, 209-400 ms).
std::mutex            g_note_mu;
ComPtr<ID3D11Device>  g_renderer;                // the renderer's device, as last noted (g_note_mu)
std::mutex            g_make_mu;
ID3D11Device*         g_made_for   = nullptr;    // the renderer's device g_device_ref was made beside (g_make_mu)
AVBufferRef*          g_device_ref = nullptr;    // the decoders' device, as FFmpeg holds it (g_make_mu)

// A device for the decoders on the adapter the renderer draws with, so their
// textures can be opened by it.
ComPtr<ID3D11Device> make_decode_device(ID3D11Device* renderer)
{
    ComPtr<IDXGIDevice>  dxgi;
    ComPtr<IDXGIAdapter> adapter;
    if (FAILED(renderer->QueryInterface(IID_PPV_ARGS(dxgi.GetAddressOf()))) ||
        FAILED(dxgi->GetAdapter(adapter.GetAddressOf())))
        return nullptr;
    const UINT flags = D3D11_CREATE_DEVICE_VIDEO_SUPPORT | D3D11_CREATE_DEVICE_BGRA_SUPPORT;
    const D3D_FEATURE_LEVEL levels[] = { D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0 };
    ComPtr<ID3D11Device> dev;
    HRESULT hr = D3D11CreateDevice(adapter.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr, flags, levels, 2,
                                   D3D11_SDK_VERSION, dev.GetAddressOf(), nullptr, nullptr);
    if (hr == E_INVALIDARG)   // a runtime that does not know 11.1
        hr = D3D11CreateDevice(adapter.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr, flags, levels + 1, 1,
                               D3D11_SDK_VERSION, dev.GetAddressOf(), nullptr, nullptr);
    if (FAILED(hr))
    {
        ::dil::log_warning("video", "no device for the decoders (0x%08lx): videos decode on the CPU", (unsigned long)hr);
        return nullptr;
    }
    // Every decoding thread shares it, and FFmpeg calls it from each.
    ComPtr<ID3D10Multithread> mt;
    if (SUCCEEDED(dev.As(&mt)))
        mt->SetMultithreadProtected(TRUE);
    return dev;
}

} // namespace

AVPixelFormat  hw_pixel_format() { return AV_PIX_FMT_D3D11; }
AVHWDeviceType hw_device_type() { return AV_HWDEVICE_TYPE_D3D11VA; }
bool           hw_converts() { return true; }

// The renderer's device, noted on the frame thread; the decoders' device is made
// from it on a decoding thread (see g_note_mu / g_make_mu).
AVBufferRef* hw_device_for_renderer()
{
    ID3D11Device* dev = (ID3D11Device*)gpu::native_device();
    std::lock_guard<std::mutex> lk(g_note_mu);
    if (dev != g_renderer.Get())
        g_renderer = dev;   // a new one (a lost device made again): the next decoder makes a device beside it
    return nullptr;
}

AVBufferRef* hw_device_for_decoder()
{
    const Ff* f = ff();
    if (!f)
        return nullptr;
    std::lock_guard<std::mutex> make(g_make_mu);
    ComPtr<ID3D11Device> renderer;
    {
        std::lock_guard<std::mutex> lk(g_note_mu);
        renderer = g_renderer;   // held here: a new one noted meanwhile is made beside next time
    }
    if (!renderer)
        return nullptr;
    if (g_made_for != renderer.Get())
    {
        if (g_device_ref)
            f->av_buffer_unref(&g_device_ref);
        g_made_for = renderer.Get();
        ComPtr<ID3D11Device> dec = make_decode_device(renderer.Get());
        if (!dec)
            return nullptr;
        AVBufferRef* ref = f->av_hwdevice_ctx_alloc(AV_HWDEVICE_TYPE_D3D11VA);
        if (!ref)
            return nullptr;
        AVHWDeviceContext*      hw = (AVHWDeviceContext*)ref->data;
        AVD3D11VADeviceContext* d  = (AVD3D11VADeviceContext*)hw->hwctx;
        d->device = dec.Detach();   // FFmpeg's reference now
        if (f->av_hwdevice_ctx_init(ref) < 0)
        {
            f->av_buffer_unref(&ref);
            return nullptr;
        }
        g_device_ref = ref;
    }
    return g_device_ref ? f->av_buffer_ref(g_device_ref) : nullptr;
}

namespace {

DXGI_COLOR_SPACE_TYPE input_space(const AVFrame* f)
{
    if (f->color_trc == AVCOL_TRC_SMPTE2084)
        return DXGI_COLOR_SPACE_YCBCR_STUDIO_G2084_LEFT_P2020;
    if (f->color_trc == AVCOL_TRC_ARIB_STD_B67)
        return DXGI_COLOR_SPACE_YCBCR_STUDIO_GHLG_TOPLEFT_P2020;
    const bool full = f->color_range == AVCOL_RANGE_JPEG;
    switch (f->colorspace)
    {
    case AVCOL_SPC_BT2020_NCL:
    case AVCOL_SPC_BT2020_CL:
        return full ? DXGI_COLOR_SPACE_YCBCR_FULL_G22_LEFT_P2020 : DXGI_COLOR_SPACE_YCBCR_STUDIO_G22_LEFT_P2020;
    case AVCOL_SPC_BT470BG:
    case AVCOL_SPC_SMPTE170M:
        return full ? DXGI_COLOR_SPACE_YCBCR_FULL_G22_LEFT_P601 : DXGI_COLOR_SPACE_YCBCR_STUDIO_G22_LEFT_P601;
    case AVCOL_SPC_BT709:
        return full ? DXGI_COLOR_SPACE_YCBCR_FULL_G22_LEFT_P709 : DXGI_COLOR_SPACE_YCBCR_STUDIO_G22_LEFT_P709;
    default:
        if (f->height >= 720)
            return full ? DXGI_COLOR_SPACE_YCBCR_FULL_G22_LEFT_P709 : DXGI_COLOR_SPACE_YCBCR_STUDIO_G22_LEFT_P709;
        return full ? DXGI_COLOR_SPACE_YCBCR_FULL_G22_LEFT_P601 : DXGI_COLOR_SPACE_YCBCR_STUDIO_G22_LEFT_P601;
    }
}

D3D11_VIDEO_PROCESSOR_ROTATION rotation_of(int degrees)
{
    return degrees == 90    ? D3D11_VIDEO_PROCESSOR_ROTATION_90
           : degrees == 180 ? D3D11_VIDEO_PROCESSOR_ROTATION_180
           : degrees == 270 ? D3D11_VIDEO_PROCESSOR_ROTATION_270
                            : D3D11_VIDEO_PROCESSOR_ROTATION_IDENTITY;
}

//-----------------------------------------------------------------------------
// The shared textures
//-----------------------------------------------------------------------------
//
// One converted frame: an RGBA texture on the decoders' device, shared by an NT
// handle with a keyed mutex. Key 0: the decoder may write it; key 1: written,
// the renderer may read it. A frame never shown (skipped, dropped by a seek)
// comes back still at key 1, so the decoder takes either key.

std::atomic<uint64_t> g_shared_serial{ 0 };

struct SharedTex
{
    ComPtr<ID3D11Texture2D>                tex;
    ComPtr<IDXGIKeyedMutex>                mutex;
    HANDLE                                 handle = nullptr;
    ComPtr<ID3D11VideoProcessorOutputView> view;
    ID3D11VideoProcessorEnumerator*        view_of = nullptr;   // the enumerator `view` was made with
    int      w = 0, h = 0;
    uint64_t serial = ++g_shared_serial;   // what the renderer's side caches it by
    ~SharedTex()
    {
        if (handle)
            ::CloseHandle(handle);
    }
};

// The textures no frame holds, for the next frames. Shared with the frames'
// deleters, which may run after the converter has gone.
struct TexPool
{
    std::mutex                              mu;
    std::vector<std::unique_ptr<SharedTex>> free;
};

constexpr size_t kPoolMax = 8;

std::unique_ptr<SharedTex> make_shared_tex(ID3D11Device* dev, int w, int h)
{
    auto s = std::make_unique<SharedTex>();
    D3D11_TEXTURE2D_DESC d{};
    d.Width            = (UINT)w;
    d.Height           = (UINT)h;
    d.MipLevels        = 1;
    d.ArraySize        = 1;
    d.Format           = DXGI_FORMAT_R8G8B8A8_UNORM;   // gpu::create_target_texture()'s, for the copy
    d.SampleDesc.Count = 1;
    d.Usage            = D3D11_USAGE_DEFAULT;
    d.BindFlags        = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    d.MiscFlags        = D3D11_RESOURCE_MISC_SHARED_NTHANDLE | D3D11_RESOURCE_MISC_SHARED_KEYEDMUTEX;
    ComPtr<IDXGIResource1> res;
    if (FAILED(dev->CreateTexture2D(&d, nullptr, s->tex.GetAddressOf())) ||
        FAILED(s->tex.As(&s->mutex)) || FAILED(s->tex.As(&res)) ||
        FAILED(res->CreateSharedHandle(nullptr, DXGI_SHARED_RESOURCE_READ | DXGI_SHARED_RESOURCE_WRITE, nullptr,
                                       &s->handle)))
        return nullptr;
    s->w = w;
    s->h = h;
    return s;
}

// The decoding thread's side: one per Player.
struct Conv
{
    ComPtr<ID3D11Device>                   device;
    ComPtr<ID3D11VideoDevice>              vdevice;
    ComPtr<ID3D11VideoContext>             context;
    ComPtr<ID3D11VideoContext1>            context1;
    ComPtr<ID3D11VideoProcessorEnumerator> enumerator;
    ComPtr<ID3D11VideoProcessor>           processor;
    UINT in_w = 0, in_h = 0;
    int  out_w = 0, out_h = 0;
    ID3D11Texture2D* input_tex = nullptr;
    std::unordered_map<UINT, ComPtr<ID3D11VideoProcessorInputView>> inputs;   // by array slice
    std::shared_ptr<TexPool> pool = std::make_shared<TexPool>();
};

// A texture of w x h at key 0, held by this thread: from the pool, or new.
std::unique_ptr<SharedTex> take_tex(Conv& c, int w, int h)
{
    for (;;)
    {
        std::unique_ptr<SharedTex> s;
        {
            std::lock_guard<std::mutex> lk(c.pool->mu);
            if (c.pool->free.empty())
                break;
            s = std::move(c.pool->free.back());
            c.pool->free.pop_back();
        }
        if (s->w != w || s->h != h)
            continue;   // a size gone by: let it go
        // Shown (key 0) or never shown (key 1): the frame holding it is gone either way.
        if (s->mutex->AcquireSync(0, 0) == S_OK || s->mutex->AcquireSync(1, 0) == S_OK)
            return s;
    }
    std::unique_ptr<SharedTex> s = make_shared_tex(c.device.Get(), w, h);
    if (s && s->mutex->AcquireSync(0, 0) != S_OK)
        return nullptr;
    return s;
}

// The renderer's side: the shared textures it opened, by serial. Frame thread.
struct Opened
{
    ComPtr<ID3D11Texture2D> tex;
    ComPtr<IDXGIKeyedMutex> mutex;
};

struct Present
{
    ID3D11Device*                         device = nullptr;   // the renderer's these were opened on
    ComPtr<ID3D11DeviceContext>           context;
    std::unordered_map<uint64_t, Opened>  opened;
};

constexpr size_t kOpenedMax = 16;

} // namespace

bool hw_convert(void*& state, const AVFrame* frame, int w, int h, int rotation, Frame& out)
{
    ID3D11Texture2D* in_tex = (ID3D11Texture2D*)frame->data[0];
    const UINT       slice  = (UINT)(intptr_t)frame->data[1];
    if (!in_tex || w <= 0 || h <= 0 || !frame->hw_frames_ctx)
        return false;
    AVHWFramesContext*      fc = (AVHWFramesContext*)frame->hw_frames_ctx->data;
    AVD3D11VADeviceContext* d  = (AVD3D11VADeviceContext*)fc->device_ctx->hwctx;

    Conv* c = (Conv*)state;
    if (!c)
    {
        c     = new Conv();
        state = c;
        c->device = d->device;
        if (FAILED(c->device.As(&c->vdevice)) || FAILED(d->device_context->QueryInterface(IID_PPV_ARGS(c->context.GetAddressOf()))))
            return false;
        c->context.As(&c->context1);
    }
    if (!c->vdevice || !c->context)
        return false;

    D3D11_TEXTURE2D_DESC in_desc{};
    in_tex->GetDesc(&in_desc);
    if (!c->processor || c->in_w != in_desc.Width || c->in_h != in_desc.Height || c->out_w != w || c->out_h != h)
    {
        c->processor.Reset();
        c->enumerator.Reset();
        c->inputs.clear();
        c->input_tex = nullptr;
        D3D11_VIDEO_PROCESSOR_CONTENT_DESC cd{};
        cd.InputFrameFormat = D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE;
        cd.InputWidth       = in_desc.Width;
        cd.InputHeight      = in_desc.Height;
        cd.OutputWidth      = (UINT)w;
        cd.OutputHeight     = (UINT)h;
        cd.Usage            = D3D11_VIDEO_USAGE_PLAYBACK_NORMAL;
        if (FAILED(c->vdevice->CreateVideoProcessorEnumerator(&cd, c->enumerator.GetAddressOf())) ||
            FAILED(c->vdevice->CreateVideoProcessor(c->enumerator.Get(), 0, c->processor.GetAddressOf())))
            return false;
        c->in_w  = in_desc.Width;
        c->in_h  = in_desc.Height;
        c->out_w = w;
        c->out_h = h;
        c->context->VideoProcessorSetStreamAutoProcessingMode(c->processor.Get(), 0, FALSE);
    }
    if (c->input_tex != in_tex)
    {
        c->inputs.clear();
        c->input_tex = in_tex;
    }
    ComPtr<ID3D11VideoProcessorInputView>& view = c->inputs[slice];
    if (!view)
    {
        D3D11_VIDEO_PROCESSOR_INPUT_VIEW_DESC v{};
        v.ViewDimension        = D3D11_VPIV_DIMENSION_TEXTURE2D;
        v.Texture2D.ArraySlice = slice;
        if (FAILED(c->vdevice->CreateVideoProcessorInputView(in_tex, c->enumerator.Get(), &v, view.GetAddressOf())))
            return false;
    }

    std::unique_ptr<SharedTex> s = take_tex(*c, w, h);
    if (!s)
        return false;
    if (!s->view || s->view_of != c->enumerator.Get())
    {
        s->view.Reset();
        D3D11_VIDEO_PROCESSOR_OUTPUT_VIEW_DESC v{};
        v.ViewDimension = D3D11_VPOV_DIMENSION_TEXTURE2D;
        if (FAILED(c->vdevice->CreateVideoProcessorOutputView(s->tex.Get(), c->enumerator.Get(), &v, s->view.GetAddressOf())))
        {
            s->mutex->ReleaseSync(0);
            return false;
        }
        s->view_of = c->enumerator.Get();
    }

    // The decoder's surface is aligned up: only the picture in it.
    const RECT src{ (LONG)frame->crop_left, (LONG)frame->crop_top, (LONG)frame->width - (LONG)frame->crop_right,
                    (LONG)frame->height - (LONG)frame->crop_bottom };
    const RECT dst{ 0, 0, (LONG)w, (LONG)h };
    ID3D11VideoContext*   vc = c->context.Get();
    ID3D11VideoProcessor* p  = c->processor.Get();
    D3D11_VIDEO_PROCESSOR_STREAM stream{};
    stream.Enable        = TRUE;
    stream.pInputSurface = view.Get();
    // FFmpeg's lock on the decoders' context: the other players' decoders use it too.
    d->lock(d->lock_ctx);
    vc->VideoProcessorSetStreamSourceRect(p, 0, TRUE, &src);
    vc->VideoProcessorSetStreamDestRect(p, 0, TRUE, &dst);
    vc->VideoProcessorSetOutputTargetRect(p, TRUE, &dst);
    vc->VideoProcessorSetStreamRotation(p, 0, rotation != 0, rotation_of(rotation));
    vc->VideoProcessorSetStreamFrameFormat(p, 0, D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE);
    if (c->context1)
    {
        c->context1->VideoProcessorSetStreamColorSpace1(p, 0, input_space(frame));
        c->context1->VideoProcessorSetOutputColorSpace1(p, DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709);
    }
    const bool ok = SUCCEEDED(vc->VideoProcessorBlt(p, s->view.Get(), 0, 1, &stream));
    d->device_context->Flush();   // to the GPU now, not with the decoder's next batch
    d->unlock(d->lock_ctx);
    s->mutex->ReleaseSync(ok ? 1 : 0);
    if (!ok)
        return false;

    // Back to the pool when the frame goes, shown or not.
    std::shared_ptr<TexPool> pool = c->pool;
    out.shared = std::shared_ptr<void>(s.release(), [pool](void* v) {
        std::unique_ptr<SharedTex> t((SharedTex*)v);
        std::lock_guard<std::mutex> lk(pool->mu);
        if (pool->free.size() < kPoolMax)
            pool->free.push_back(std::move(t));
    });
    return true;
}

void hw_convert_free(void*& state)
{
    delete (Conv*)state;
    state = nullptr;
}

bool hw_present_shared(void*& state, const Frame& f, TextureId target)
{
    ID3D11Device*    dev     = (ID3D11Device*)gpu::native_device();
    ID3D11Texture2D* out_tex = (ID3D11Texture2D*)gpu::native_texture(target);
    const SharedTex* s       = (const SharedTex*)f.shared.get();
    if (!dev || !out_tex || !s)
        return false;

    Present* p = (Present*)state;
    if (p && p->device != dev)
    {
        delete p;
        p = nullptr;
    }
    if (!p)
    {
        p         = new Present();
        state     = p;
        p->device = dev;
        dev->GetImmediateContext(p->context.GetAddressOf());
    }

    auto it = p->opened.find(s->serial);
    if (it == p->opened.end())
    {
        if (p->opened.size() >= kOpenedMax)
            p->opened.clear();   // textures of frames long gone
        ComPtr<ID3D11Device1> dev1;
        Opened o;
        if (FAILED(dev->QueryInterface(IID_PPV_ARGS(dev1.GetAddressOf()))) ||
            FAILED(dev1->OpenSharedResource1(s->handle, IID_PPV_ARGS(o.tex.GetAddressOf()))) ||
            FAILED(o.tex.As(&o.mutex)))
            return false;
        it = p->opened.emplace(s->serial, std::move(o)).first;
    }

    // Key 1: written and not read yet. Key 0: read before (the same frame put up
    // again, after a lost device or a resize); the decoder does not write it
    // again while the frame holds it.
    IDXGIKeyedMutex* m = it->second.mutex.Get();
    if (m->AcquireSync(1, 0) != S_OK && m->AcquireSync(0, 0) != S_OK)
        return true;   // not this frame; the one shown stays
    p->context->CopyResource(out_tex, it->second.tex.Get());
    m->ReleaseSync(0);
    return true;
}

// Frames reach the frame thread converted (Frame::shared): never called here.
bool hw_blit(void*&, AVFrame*, AVBufferRef*, TextureId, int, int, int) { return false; }
const char* hw_decoder_name(AVCodecID) { return nullptr; }

void hw_blit_free(void*& state, bool /*context_alive*/)
{
    delete (Present*)state;
    state = nullptr;
}

} // namespace video
} // namespace dil
