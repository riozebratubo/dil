#include "dil/support/dil_win32_surface.h"

#include <dwmapi.h>
#pragma comment(lib, "dwmapi.lib")   // DwmGetCompositionTimingInfo (frame pacing)

#if defined(_WIN32) && defined(DIL_GPU_DISPATCH)

#include <GL/GL.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "dil/render/dil_gpu.h"
#include "dil/runtime/dil.h"
#include "dil/runtime/dil_log.h"
#include "dil/support/dil_desktop_win32.h"

#ifdef DIL_HAVE_D3D11
#include "dil/render/dil_d3d11.h"
#endif

namespace dil {
namespace desktop {
namespace win32 {

struct Surface
{
    GraphicsApi api    = GraphicsApi::OpenGL;
    HWND        hwnd   = nullptr;
    bool        vsync  = true;
    bool        main   = false;
    bool        transparent = false;
    char        text[160] = {};

    // OpenGL
    HDC   dc = nullptr;
    HGLRC rc = nullptr;   // the main window's, shared by every surface
    // The swap interval last set for this window (it is the window's, not the
    // context's), -1 for never: another window's was left at the driver's
    // default -- 1, mostly -- so each one open added a wait for the display
    // to every frame.
    int   gl_interval = -1;

    // D3D11
#ifdef DIL_HAVE_D3D11
    dil::gpu::d3d11::WindowTarget* d3d = nullptr;
#endif
};

namespace {

// Whether this build has the OpenGL renderer: an app that did not ask for
// OPENGL_FALLBACK (dil/cmake/dil_windows_optin.cmake) has Direct3D 11 alone.
// A constant, so every OpenGL branch below is dropped with what it calls.
#ifdef DIL_NO_GL
constexpr bool kHasGl = false;
#else
constexpr bool kHasGl = true;
#endif

Surface* g_main = nullptr;

using SwapIntervalFn = BOOL(WINAPI*)(int);

// How many refreshes a swap of the current window waits for (0: none).
void set_gl_interval(int n)
{
    static SwapIntervalFn fn = (SwapIntervalFn)::wglGetProcAddress("wglSwapIntervalEXT");
    if (fn)
        fn(n);
}

void set_gl_vsync(bool on) { set_gl_interval(on ? 1 : 0); }

Surface* create_gl_main(HWND hwnd, const SurfaceOptions& o)
{
    Surface* s = new Surface();
    s->api     = GraphicsApi::OpenGL;
    s->hwnd    = hwnd;
    s->main    = true;
    s->vsync   = o.vsync;
    if (!create_gl(hwnd, s->dc, s->rc))
    {
        printf("dil: cannot create an OpenGL context\n");
        delete s;
        return nullptr;
    }
    dil::draw_shared().gl_keep_host_state = false;   // this context is ours alone
    dil::gpu::select(dil::gpu::Api::OpenGL);
    if (!dil::gpu::init())
        printf("dil: DIL's renderer could not start; the window will be blank\n");
    set_gl_vsync(o.vsync);
    s->gl_interval = o.vsync ? 1 : 0;
    const char* ver = (const char*)glGetString(GL_VERSION);
    const char* dev = (const char*)glGetString(GL_RENDERER);
    snprintf(s->text, sizeof s->text, "OpenGL %s (%s)", ver ? ver : "?", dev ? dev : "?");
    return s;
}

// An OpenGL window whose framebuffer's alpha DWM honours: blur behind it, over
// a region with nothing in it, so nothing is blurred and only the alpha stays
// (what GLFW does for a transparent framebuffer). DWM takes it premultiplied,
// as DIL draws.
bool see_through_gl(HWND hwnd)
{
    struct BlurBehind
    {
        DWORD dwFlags;
        BOOL  fEnable;
        HRGN  hRgnBlur;
        BOOL  fTransitionOnMaximized;
    };
    using EnableBlur = HRESULT(WINAPI*)(HWND, const BlurBehind*);
    static EnableBlur enable = []() -> EnableBlur {
        HMODULE dwm = ::LoadLibraryW(L"dwmapi.dll");
        return dwm ? (EnableBlur)::GetProcAddress(dwm, "DwmEnableBlurBehindWindow") : nullptr;
    }();
    if (!enable)
        return false;
    HRGN       none = ::CreateRectRgn(0, 0, -1, -1);
    BlurBehind bb{ 0x1 /* DWM_BB_ENABLE */ | 0x2 /* DWM_BB_BLURREGION */, TRUE, none, FALSE };
    const HRESULT hr = enable(hwnd, &bb);
    ::DeleteObject(none);
    return SUCCEEDED(hr);
}

} // namespace

DWORD transparent_window_ex_style(Surface* main)
{
    // A composition swap chain is all the window shows: no surface of its own
    // under it for the see-through pixels to show instead of the desktop.
    return main && main->api == GraphicsApi::D3D11 ? WS_EX_NOREDIRECTIONBITMAP : 0;
}

void start_main_device(const SurfaceOptions& options, void (*ready)())
{
#ifdef DIL_HAVE_D3D11
    if (options.api == GraphicsApi::D3D11)
        dil::gpu::d3d11::start_device(options.warp, /*lazy*/ !kHasGl, ready);
#else
    (void)options;
    (void)ready;
#endif
}

bool main_device_pending()
{
#ifdef DIL_HAVE_D3D11
    return dil::gpu::d3d11::device_pending();
#else
    return false;
#endif
}

const char* main_device_note()
{
#ifdef DIL_HAVE_D3D11
    return dil::gpu::d3d11::start_note();
#else
    return "";
#endif
}

Surface* create_main_surface(HWND hwnd, const SurfaceOptions& options, GraphicsApi* api_used)
{
    Surface* s = nullptr;
#ifdef DIL_HAVE_D3D11
    if (options.api == GraphicsApi::D3D11)
    {
        dil::gpu::select(dil::gpu::Api::D3D11);
        dil::gpu::d3d11::DeviceInfo info;
        if (dil::gpu::d3d11::WindowTarget* t = dil::gpu::d3d11::create_main(hwnd, options.warp, options.vsync, info))
        {
            s        = new Surface();
            s->api   = GraphicsApi::D3D11;
            s->hwnd  = hwnd;
            s->main  = true;
            s->vsync = options.vsync;
            s->d3d   = t;
            snprintf(s->text, sizeof s->text, "%s", info.text);
        }
        else
            dil::log_warning("dil", kHasGl ? "Direct3D 11 could not start; falling back to OpenGL"
                                           : "Direct3D 11 could not start, and this app has no OpenGL fallback");
    }
#endif
    if (!s && kHasGl)
        s = create_gl_main(hwnd, options);
    if (s)
        g_main = s;
    if (api_used && s)
        *api_used = s->api;
    return s;
}

Surface* create_surface(Surface* main, HWND hwnd, bool transparent)
{
    if (!main)
        return nullptr;
    Surface* s = new Surface();
    s->api     = main->api;
    s->hwnd    = hwnd;
    s->vsync   = false;   // the main window's frame paces the loop
    s->transparent = transparent;
    snprintf(s->text, sizeof s->text, "%s", main->text);
    if ((kHasGl && main->api == GraphicsApi::OpenGL))
    {
        s->dc = ::GetDC(hwnd);
        s->rc = main->rc;
        if (!set_gl_pixel_format(s->dc))
            printf("dil: a Window's window has no pixel format; it will be blank\n");
        // Without it the corners show black; still usable.
        if (transparent && !see_through_gl(hwnd))
            s->transparent = false;
        return s;
    }
#ifdef DIL_HAVE_D3D11
    s->d3d = dil::gpu::d3d11::create_secondary(hwnd, transparent);
    if (s->d3d)
        return s;
#endif
    delete s;
    return nullptr;
}

void destroy_surface(Surface* s)
{
    if (!s)
        return;
    if ((kHasGl && s->api == GraphicsApi::OpenGL))
    {
        if (s->main)
        {
            dil::gpu::shutdown();
            // The context the textures lived in goes with the window: move the
            // generation on, so ids kept across a window recreate never pass
            // for the new context's, and the atlas and images upload again.
            dil::graphics_lost();
            ::wglMakeCurrent(nullptr, nullptr);
            if (s->rc)
                ::wglDeleteContext(s->rc);
        }
        if (s->dc && s->hwnd)
            ::ReleaseDC(s->hwnd, s->dc);
    }
#ifdef DIL_HAVE_D3D11
    else
        dil::gpu::d3d11::destroy(s->d3d);
#endif
    if (g_main == s)
        g_main = nullptr;
    delete s;
}

void resize_surface(Surface* s, int w, int h)
{
    if (!s)
        return;
#ifdef DIL_HAVE_D3D11
    if (s->api == GraphicsApi::D3D11)
        dil::gpu::d3d11::resize(s->d3d, w, h);
#else
    (void)w;
    (void)h;
#endif
}

int surface_buffer_age(Surface* s)
{
#ifdef DIL_HAVE_D3D11
    if (s && s->api == GraphicsApi::D3D11)
        return dil::gpu::d3d11::buffer_age(s->d3d);
#endif
    (void)s;
    return 0;
}

bool begin_surface(Surface* s, int w, int h, float r, float g, float b, bool keep)
{
    if (!s || w <= 0 || h <= 0)
        return false;
    if ((kHasGl && s->api == GraphicsApi::OpenGL))
    {
        if (!::wglMakeCurrent(s->dc, s->rc))
            return false;
        glViewport(0, 0, w, h);
        if (s->transparent)
            glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
        else
            glClearColor(r, g, b, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        return true;
    }
#ifdef DIL_HAVE_D3D11
    return dil::gpu::d3d11::begin(s->d3d, w, h, r, g, b, keep);
#else
    return false;
#endif
}

void render_surface(Surface* s, const dil::DrawList& dl, int w, int h)
{
    (void)s;
    dil::gpu::render(dl, w, h);
}

bool present_surface(Surface* s, const dil::ClipRect* dirty, int sync)
{
    if (!s)
        return false;
    if ((kHasGl && s->api == GraphicsApi::OpenGL))
    {
        (void)dirty;   // WGL has no partial present
        // This window's swap interval (begin_surface() left its context current).
        const int want = sync < 0 ? (s->vsync ? 1 : 0) : (sync > 4 ? 4 : sync);
        if (want != s->gl_interval)
        {
            set_gl_interval(want);
            s->gl_interval = want;
        }
        return ::SwapBuffers(s->dc) != FALSE;
    }
#ifdef DIL_HAVE_D3D11
    return dil::gpu::d3d11::present(s->d3d, dirty, sync);
#else
    return false;
#endif
}

HANDLE surface_frame_handle(Surface* s)
{
#ifdef DIL_HAVE_D3D11
    if (s && s->api == GraphicsApi::D3D11)
        return (HANDLE)dil::gpu::d3d11::frame_wait_handle(s->d3d);
#endif
    (void)s;
    return nullptr;
}

bool surface_occluded(Surface* s)
{
#ifdef DIL_HAVE_D3D11
    if (s && s->api == GraphicsApi::D3D11)
        return dil::gpu::d3d11::occluded(s->d3d);
#endif
    (void)s;
    return false;
}

void surface_frame_waited(Surface* s)
{
#ifdef DIL_HAVE_D3D11
    if (s && s->api == GraphicsApi::D3D11)
        dil::gpu::d3d11::frame_waited(s->d3d);
#else
    (void)s;
#endif
}

void displays_changed(Surface* s)
{
#ifdef DIL_HAVE_D3D11
    if (s && s->api == GraphicsApi::D3D11)
        dil::gpu::d3d11::display_changed();
#else
    (void)s;
#endif
}

bool read_surface(Surface* s, int x, int y, int w, int h, std::vector<uint8_t>& rgb)
{
    if (!s || w <= 0 || h <= 0)
        return false;
    if ((kHasGl && s->api == GraphicsApi::OpenGL))
    {
        // GL counts rows from the bottom of the framebuffer.
        RECT rc;
        ::GetClientRect(s->hwnd, &rc);
        const int fb_h = rc.bottom - rc.top;
        std::vector<uint8_t> bottom_up((size_t)w * (size_t)h * 3);
        glPixelStorei(GL_PACK_ALIGNMENT, 1);
        glReadPixels(x, fb_h - y - h, w, h, GL_RGB, GL_UNSIGNED_BYTE, bottom_up.data());
        rgb.resize(bottom_up.size());
        for (int r = 0; r < h; ++r)
            memcpy(&rgb[(size_t)r * (size_t)w * 3], &bottom_up[(size_t)(h - 1 - r) * (size_t)w * 3], (size_t)w * 3);
        return true;
    }
#ifdef DIL_HAVE_D3D11
    return dil::gpu::d3d11::read(s->d3d, x, y, w, h, rgb);
#else
    return false;
#endif
}

const char* surface_description(Surface* s)
{
    if (!s)
        return "";
#ifdef DIL_HAVE_D3D11
    // Made on a thread (start_main_device): the adapter is known by the first frame.
    if (s->api == GraphicsApi::D3D11 && dil::gpu::d3d11::device_text()[0])
        return dil::gpu::d3d11::device_text();
#endif
    return s->text;
}

GraphicsApi surface_api(Surface* s) { return s ? s->api : GraphicsApi::OpenGL; }

void simulate_device_loss(Surface* s)
{
#ifdef DIL_HAVE_D3D11
    if (s && s->api == GraphicsApi::D3D11)
        dil::gpu::d3d11::simulate_loss();
#else
    (void)s;
#endif
}

bool composition_vsync(double now, double* vsync, double* period)
{
    DWM_TIMING_INFO t{};
    t.cbSize = sizeof t;
    if (FAILED(::DwmGetCompositionTimingInfo(nullptr, &t)) || t.qpcVBlank == 0 ||
        t.rateRefresh.uiNumerator == 0)
        return false;
    LARGE_INTEGER f, q;
    ::QueryPerformanceFrequency(&f);
    ::QueryPerformanceCounter(&q);
    if (f.QuadPart <= 0)
        return false;
    const double age = (double)((LONGLONG)q.QuadPart - (LONGLONG)t.qpcVBlank) / (double)f.QuadPart;
    if (vsync)
        *vsync = now - age;
    if (period)
        *period = (double)t.rateRefresh.uiDenominator / (double)t.rateRefresh.uiNumerator;
    return true;
}

bool window_refresh_period(HWND hwnd, double* period)
{
    double     dwm      = 0.0;
    const bool have_dwm = composition_vsync(0.0, nullptr, &dwm) && dwm > 0.0;

    // The monitor's own rate, asked again when the window is on another one
    // and once a second (a mode set while it stays): not at every frame.
    static HMONITOR  seen = nullptr;
    static ULONGLONG at   = 0;
    static int       hz   = 0;
    const HMONITOR   mon  = hwnd ? ::MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST) : nullptr;
    const ULONGLONG  tick = ::GetTickCount64();
    if (mon && (mon != seen || tick - at > 1000))
    {
        seen = mon;
        at   = tick;
        hz   = 0;
        MONITORINFOEXW mi{};
        mi.cbSize = sizeof mi;
        DEVMODEW dm{};
        dm.dmSize = sizeof dm;
        if (::GetMonitorInfoW(mon, (MONITORINFO*)&mi) && ::EnumDisplaySettingsW(mi.szDevice, ENUM_CURRENT_SETTINGS, &dm) &&
            dm.dmDisplayFrequency > 1)   // (0 and 1 are "the hardware's default")
            hz = (int)dm.dmDisplayFrequency;
    }
    if (mon && hz > 1)
    {
        // A whole number of Hz, where DWM has the exact figure (59.94): DWM's
        // when it is this monitor's rate, the monitor's when it is another's.
        const bool same = have_dwm && fabs(1.0 / dwm - (double)hz) <= 1.0;
        if (period)
            *period = same ? dwm : 1.0 / (double)hz;
        return true;
    }
    if (have_dwm && period)
        *period = dwm;
    return have_dwm;
}

} // namespace win32
} // namespace desktop
} // namespace dil

#endif // _WIN32 && DIL_GPU_DISPATCH
