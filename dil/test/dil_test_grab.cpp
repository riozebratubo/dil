// dil::test::Bitmap / grab_draw_list(). See dil_test_grab.h.

#include "dil/test/dil_test_grab.h"

#include "dil/render/dil_gpu.h"
#include "dil/runtime/dil_encode.h"
#include "dil/runtime/dil_log.h"
#include "dil/runtime/dil_png.h"
#include "dil/test/dil_test.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <system_error>

#if defined(_WIN32)
#include "dil/support/dil_desktop_win32.h"
#if defined(DIL_GPU_DISPATCH) && defined(DIL_HAVE_D3D11)
#include "dil/support/dil_win32_surface.h"
#endif
#elif defined(__ANDROID__)
#include <EGL/egl.h>
#include <GLES3/gl3.h>
#elif defined(__linux__)
#include <dlfcn.h>
#elif defined(__APPLE__) && defined(DIL_IOS)
#include <dlfcn.h>
#elif defined(__APPLE__)
#define GL_SILENCE_DEPRECATION 1
#include <OpenGL/OpenGL.h>
#include <dlfcn.h>
#endif

namespace dil {
namespace test {

namespace {

// prepare_grab_context() makes the context before a screen's first frame,
// for every Screen whether or not it grabs: a machine with no GL must not
// fill a suite's output with errors it never asked about, so that attempt is
// quiet and the first grab() says what went wrong instead.
bool g_quiet         = false;
bool g_failed_quiet  = false;

#define DIL_GRAB_ERROR(...)                                                                        \
    do                                                                                             \
    {                                                                                              \
        if (!g_quiet)                                                                              \
            ::dil::log_error("dil::test", __VA_ARGS__);                                            \
    } while (0)

#if defined(DIL_SOFT)

// The software renderer (dil_soft.h) draws into memory: there is no context
// to make, on any system.
bool make_context()
{
    return true;
}

#elif defined(_WIN32)

LRESULT CALLBACK grab_wnd_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    return ::DefWindowProcW(h, m, w, l);
}

// A window of its own, never shown: dil::desktop::win32::create_window()
// always calls ShowWindow, which this avoids -- nothing about a picture
// check should put a window on the runner's screen.
bool make_context()
{
    WNDCLASSEXW wc = { sizeof(wc),  0,       &grab_wnd_proc, 0, 0, ::GetModuleHandleW(nullptr),
                       nullptr,     nullptr, nullptr,        nullptr, L"DilTestGrab", nullptr };
    ::RegisterClassExW(&wc);
    HWND hwnd = ::CreateWindowW(L"DilTestGrab", L"", WS_POPUP, 0, 0, 64, 64, nullptr, nullptr,
                                wc.hInstance, nullptr);
    if (!hwnd)
    {
        DIL_GRAB_ERROR("grab(): could not create the offscreen window");
        return false;
    }
#if defined(DIL_GPU_DISPATCH) && defined(DIL_HAVE_D3D11)
    // DIL_TEST_RENDERER=d3d11 draws the pictures with Direct3D 11 instead,
    // dIL_TEST_WARP=1 on the software rasteriser; the goldens
    // stay the ones OpenGL made, which is the comparison.
    const char* renderer = std::getenv("DIL_TEST_RENDERER");
    if (renderer && std::strcmp(renderer, "d3d11") == 0)
    {
        dil::desktop::win32::SurfaceOptions so;
        so.api  = dil::desktop::win32::GraphicsApi::D3D11;
        so.warp = std::getenv("DIL_TEST_WARP") != nullptr;
        if (!dil::desktop::win32::create_main_surface(hwnd, so))
        {
            DIL_GRAB_ERROR("grab(): no Direct3D 11 device; picture checks will all fail");
            return false;
        }
        return true;
    }
    dil::gpu::select(dil::gpu::Api::OpenGL);
#endif
    HDC   dc;
    HGLRC rc;
    if (!dil::desktop::win32::create_gl(hwnd, dc, rc))
    {
        DIL_GRAB_ERROR("grab(): no OpenGL context; picture checks will all fail");
        return false;
    }
    return true;
}

#elif defined(__ANDROID__)

// No window at all: a plain executable (dil_add_test's Android target) has
// none, and a pbuffer surface does not need one either.
bool make_context()
{
    EGLDisplay dpy = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    if (dpy == EGL_NO_DISPLAY || !eglInitialize(dpy, nullptr, nullptr))
    {
        DIL_GRAB_ERROR("grab(): eglGetDisplay/eglInitialize failed (%d)", (int)eglGetError());
        return false;
    }
    const EGLint cfg_attribs[] = {
        EGL_SURFACE_TYPE,    EGL_PBUFFER_BIT,
        EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT,
        EGL_RED_SIZE,        8,
        EGL_GREEN_SIZE,      8,
        EGL_BLUE_SIZE,       8,
        EGL_ALPHA_SIZE,      8,
        EGL_NONE,
    };
    EGLConfig cfg;
    EGLint    n = 0;
    if (!eglChooseConfig(dpy, cfg_attribs, &cfg, 1, &n) || n < 1)
    {
        DIL_GRAB_ERROR("grab(): eglChooseConfig found no usable config");
        return false;
    }
    const EGLint surf_attribs[] = { EGL_WIDTH, 64, EGL_HEIGHT, 64, EGL_NONE };
    EGLSurface   surf           = eglCreatePbufferSurface(dpy, cfg, surf_attribs);
    const EGLint ctx_attribs[]  = { EGL_CONTEXT_MAJOR_VERSION, 3, EGL_NONE };
    EGLContext   ctx            = eglCreateContext(dpy, cfg, EGL_NO_CONTEXT, ctx_attribs);
    if (surf == EGL_NO_SURFACE || ctx == EGL_NO_CONTEXT || !eglMakeCurrent(dpy, surf, surf, ctx))
    {
        DIL_GRAB_ERROR("grab(): could not make the EGL pbuffer current (%d)", (int)eglGetError());
        return false;
    }
    return true;
}

#elif defined(__linux__)

// No window and no display server: EGL on Mesa's surfaceless platform -- llvmpipe when
// there is no GPU, or LIBGL_ALWAYS_SOFTWARE=1 for pictures that match the goldens bit for bit -- with a
// desktop GL 3.3 core context, else GLES 3. EGL is opened at run time, as the Linux host does, so a test
// program links nothing for it; dil_gl.cpp fetches every GL entry point through the same eglGetProcAddress.
namespace egl_dl {
typedef void* (*GetProc)(const char*);
typedef void* (*GetPlatformDisplay)(unsigned, void*, const intptr_t*);
typedef unsigned (*Initialize)(void*, int*, int*);
typedef unsigned (*BindAPI)(unsigned);
typedef unsigned (*ChooseConfig)(void*, const int*, void**, int, int*);
typedef void* (*CreateContext)(void*, void*, void*, const int*);
typedef unsigned (*MakeCurrent)(void*, void*, void*, void*);
GetProc g_get_proc = nullptr;
void*   proc(const char* n) { return g_get_proc ? g_get_proc(n) : nullptr; }
} // namespace egl_dl

bool make_context()
{
    using namespace egl_dl;
    void* lib = ::dlopen("libEGL.so.1", RTLD_NOW | RTLD_LOCAL);
    if (!lib)
    {
        DIL_GRAB_ERROR("grab(): no libEGL.so.1; picture checks will all fail");
        return false;
    }
    g_get_proc = (GetProc)::dlsym(lib, "eglGetProcAddress");
    auto gpd   = (GetPlatformDisplay)::dlsym(lib, "eglGetPlatformDisplay");
    auto init  = (Initialize)::dlsym(lib, "eglInitialize");
    auto bind  = (BindAPI)::dlsym(lib, "eglBindAPI");
    auto choose = (ChooseConfig)::dlsym(lib, "eglChooseConfig");
    auto create = (CreateContext)::dlsym(lib, "eglCreateContext");
    auto current = (MakeCurrent)::dlsym(lib, "eglMakeCurrent");
    if (!g_get_proc || !gpd || !init || !bind || !choose || !create || !current)
        return false;
    const unsigned kSurfacelessMesa = 0x31DD, kOpenGLApi = 0x30A2, kOpenGLESApi = 0x30A0;
    void* dpy = gpd(kSurfacelessMesa, nullptr, nullptr);
    int   major = 0, minor = 0;
    if (!dpy || !init(dpy, &major, &minor))
    {
        DIL_GRAB_ERROR("grab(): no EGL surfaceless display (Mesa needed); picture checks will all fail");
        return false;
    }
    for (int pass = 0; pass < 2; ++pass)
    {
        const bool gles = pass == 1;
        if (!bind(gles ? kOpenGLESApi : kOpenGLApi))
            continue;
        // EGL_SURFACE_TYPE 0 (no surface: EGL_KHR_surfaceless_context), EGL_RENDERABLE_TYPE GL or ES3, RGBA8.
        const int cfg_attribs[] = { 0x3033, 0, 0x3040, gles ? 0x40 : 0x8, 0x3024, 8, 0x3023, 8, 0x3022, 8, 0x3021, 8, 0x3038 };
        void* cfg = nullptr;
        int   n   = 0;
        if (!choose(dpy, cfg_attribs, &cfg, 1, &n) || n < 1)
            continue;
        const int desktop[] = { 0x3098, 3, 0x30FB, 3, 0x30FD, 0x1, 0x3038 };   // 3.3 core
        const int es3[]     = { 0x3098, 3, 0x3038 };
        void* ctx = create(dpy, cfg, nullptr, gles ? es3 : desktop);
        if (ctx && current(dpy, nullptr, nullptr, ctx))
        {
            dil::gpu::set_gl_loader(&egl_dl::proc);
            return true;
        }
    }
    DIL_GRAB_ERROR("grab(): no OpenGL 3.3 or GLES 3 context on EGL; picture checks will all fail");
    return false;
}

#elif defined(__APPLE__) && defined(DIL_IOS)

// iOS: no window and no layer. OpenGL ES 3.0 through an EAGLContext with no drawable --
// render_to_rgba() draws into a framebuffer object of its own -- which works in the simulator on a Mac with no GPU
// (Apple's software renderer); or, with DIL_GPU_DISPATCH + DIL_HAVE_METAL and DIL_TEST_RENDERER=metal, the Metal
// backend on a device that has one (not in a simulator on a virtual machine: MTLCreateSystemDefaultDevice is nil).
// The context is made in dil_test_grab_ios.mm, being Objective-C.
extern "C" bool dil_test_ios_make_eagl();

void* eagl_proc(const char* name) { return ::dlsym(RTLD_DEFAULT, name); }

bool make_context()
{
#if defined(DIL_GPU_DISPATCH) && defined(DIL_HAVE_METAL)
    const char* renderer = std::getenv("DIL_TEST_RENDERER");
    if (renderer && std::strcmp(renderer, "metal") == 0)
    {
        dil::gpu::select(dil::gpu::Api::Metal);
        return true;
    }
    dil::gpu::select(dil::gpu::Api::OpenGL);
#endif
    if (!dil_test_ios_make_eagl())
    {
        DIL_GRAB_ERROR("grab(): no OpenGL ES 3 context through EAGL; picture checks will all fail");
        return false;
    }
    dil::gpu::set_gl_loader(&eagl_proc);
    return true;
}

#elif defined(__APPLE__)

// No window: a CGL context with no drawable -- render_to_rgba() draws into a framebuffer object
// of its own -- on the machine's GPU, or Apple's software renderer where there is none (a virtual machine).
// OpenGL 4.1 core takes dil_gl.cpp's `#version 330 core`; the entry points come from the OpenGL framework.
// With DIL_GPU_DISPATCH + DIL_HAVE_METAL, DIL_TEST_RENDERER=metal selects the Metal backend instead (no context).
void* cgl_proc(const char* name)
{
    static void* lib = ::dlopen("/System/Library/Frameworks/OpenGL.framework/OpenGL", RTLD_LAZY | RTLD_LOCAL);
    return lib ? ::dlsym(lib, name) : nullptr;
}

bool make_context()
{
#if defined(DIL_GPU_DISPATCH) && defined(DIL_HAVE_METAL)
    // DIL_TEST_RENDERER=metal draws the pictures with the Metal backend instead: an offscreen device and no layer
    // (dil::gpu::init() picks the system's default device; render_to_rgba() needs nothing else). The goldens stay
    // the ones OpenGL made, which is the comparison.
    const char* renderer = std::getenv("DIL_TEST_RENDERER");
    if (renderer && std::strcmp(renderer, "metal") == 0)
    {
        dil::gpu::select(dil::gpu::Api::Metal);
        return true;   // ensure_context()'s init() makes the device, or reports there is none
    }
    dil::gpu::select(dil::gpu::Api::OpenGL);
#endif
    for (int pass = 0; pass < 2; ++pass)
    {
        CGLPixelFormatAttribute attrs[] = { kCGLPFAOpenGLProfile, (CGLPixelFormatAttribute)kCGLOGLPVersion_GL4_Core,
                                            kCGLPFAColorSize, (CGLPixelFormatAttribute)24,
                                            kCGLPFAAlphaSize, (CGLPixelFormatAttribute)8,
                                            kCGLPFAAllowOfflineRenderers,
                                            pass == 0 ? kCGLPFAAccelerated : (CGLPixelFormatAttribute)0,
                                            (CGLPixelFormatAttribute)0 };
        CGLPixelFormatObj pf = nullptr;
        GLint             n  = 0;
        if (CGLChoosePixelFormat(attrs, &pf, &n) != kCGLNoError || !pf)
            continue;
        CGLContextObj ctx = nullptr;
        const CGLError e = CGLCreateContext(pf, nullptr, &ctx);
        CGLDestroyPixelFormat(pf);
        if (e == kCGLNoError && ctx && CGLSetCurrentContext(ctx) == kCGLNoError)
        {
            dil::gpu::set_gl_loader(&cgl_proc);
            return true;
        }
    }
    DIL_GRAB_ERROR("grab(): no OpenGL 4.1 core context through CGL; picture checks will all fail");
    return false;
}

#else

bool make_context()
{
    DIL_GRAB_ERROR("grab(): no offscreen GL context on this platform");
    return false;
}

#endif

// Made once, kept for the rest of the process: a test program draws nothing
// else, so there is never a second context to juggle.
bool ensure_context()
{
    static bool tried = false;
    static bool ok    = false;
    if (!tried)
    {
        tried = true;
        ok    = make_context() && dil::gpu::init();
        if (!ok)
            DIL_GRAB_ERROR("grab(): the offscreen GL context could not be made ready");
        if (!ok && g_quiet)
            g_failed_quiet = true;
    }
    else if (!ok && g_failed_quiet && !g_quiet)
    {
        g_failed_quiet = false;
        dil::log_error("dil::test", "grab(): no offscreen graphics context on this machine; picture checks will all fail");
    }
    return ok;
}

// The directory a golden (or its .actual/.diff) goes in, made when missing:
// a suite's first -update-goldens, or its first run with no golden/ yet.
void make_parent_dirs(const std::string& path)
{
    const size_t slash = path.find_last_of("/\\");
    if (slash == std::string::npos || slash == 0)
        return;
    std::error_code ec;
    std::filesystem::create_directories(std::filesystem::u8path(path.substr(0, slash)), ec);
}

bool write_png(const std::string& path, const std::vector<uint8_t>& rgba, int w, int h)
{
    make_parent_dirs(path);
    return dil::write_image_file(path, rgba.data(), w, h);
}

// Straight-alpha, 4 channels, 0..1: a fully transparent pixel always matches
// another regardless of its (meaningless) colour bytes.
double pixel_distance(const uint8_t* a, const uint8_t* b)
{
    if (a[3] == 0 && b[3] == 0)
        return 0.0;
    int d = 0;
    for (int c = 0; c < 4; ++c)
        d += std::abs((int)a[c] - (int)b[c]);
    return (double)d / (4.0 * 255.0);
}

std::string strip_ext(const std::string& path)
{
    const size_t dot   = path.rfind('.');
    const size_t slash = path.find_last_of("/\\");
    if (dot == std::string::npos || (slash != std::string::npos && dot < slash))
        return path;
    return path.substr(0, dot);
}

bool read_file(const std::string& path, std::vector<uint8_t>& out)
{
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f)
        return false;
    std::fseek(f, 0, SEEK_END);
    const long n = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    out.resize(n > 0 ? (size_t)n : 0);
    const size_t got = out.empty() ? 0 : std::fread(out.data(), 1, out.size(), f);
    std::fclose(f);
    return got == out.size();
}

} // namespace

bool prepare_grab_context()
{
    g_quiet       = true;
    const bool ok = ensure_context();
    g_quiet       = false;
    return ok;
}

namespace {
struct RegisterGrab
{
    RegisterGrab() { detail::register_grab_context(&prepare_grab_context); }
} g_register_grab;
} // namespace

Bitmap grab_draw_list(const DrawList& dl, int w, int h)
{
    Bitmap bmp;
    if (!ensure_context())
        return bmp;
    if (!dil::gpu::render_to_rgba(dl, w, h, bmp.rgba))
    {
        DIL_GRAB_ERROR("grab(): render_to_rgba(%d, %d) failed", w, h);
        bmp.rgba.clear();
        return bmp;
    }
    bmp.w = w;
    bmp.h = h;
    return bmp;
}

Bitmap Bitmap::crop(const Rect& r) const
{
    Bitmap out;
    if (!ok())
        return out;
    const int x0 = std::max(0, (int)std::floor(r.x));
    const int y0 = std::max(0, (int)std::floor(r.y));
    const int x1 = std::min(w, (int)std::ceil(r.x + r.w));
    const int y1 = std::min(h, (int)std::ceil(r.y + r.h));
    if (x1 <= x0 || y1 <= y0)
        return out;
    out.w = x1 - x0;
    out.h = y1 - y0;
    out.rgba.resize((size_t)out.w * (size_t)out.h * 4);
    for (int y = 0; y < out.h; ++y)
    {
        const uint8_t* src = &rgba[((size_t)(y + y0) * (size_t)w + (size_t)x0) * 4];
        uint8_t*       dst = &out.rgba[(size_t)y * (size_t)out.w * 4];
        std::memcpy(dst, src, (size_t)out.w * 4);
    }
    return out;
}

bool Bitmap::matches(const std::string& golden_path, const MatchOptions& opts) const
{
    if (!ok())
    {
        dil::log_error("dil::test", "matches(%s): grab() produced nothing to compare", golden_path.c_str());
        return false;
    }

    if (dil::test::update_goldens())
    {
        if (!write_png(golden_path, rgba, w, h))
        {
            dil::log_error("dil::test", "matches(%s): could not write the golden", golden_path.c_str());
            return false;
        }
        dil::log_info("dil::test", "golden written: %s", golden_path.c_str());
        return true;
    }

    std::vector<uint8_t> file;
    if (!read_file(golden_path, file))
    {
        const std::string actual = strip_ext(golden_path) + ".actual.png";
        write_png(actual, rgba, w, h);
        dil::log_error("dil::test", "matches(%s): no golden there; wrote %s (-update-goldens to accept it)",
                       golden_path.c_str(), actual.c_str());
        return false;
    }

    std::vector<uint8_t> golden;
    int                  gw = 0, gh = 0;
    std::string          err;
    if (!dil::decode_png(file.data(), file.size(), golden, gw, gh, err))
    {
        dil::log_error("dil::test", "matches(%s): does not decode as a PNG: %s", golden_path.c_str(),
                       err.c_str());
        return false;
    }
    if (gw != w || gh != h)
    {
        const std::string actual = strip_ext(golden_path) + ".actual.png";
        write_png(actual, rgba, w, h);
        dil::log_error("dil::test", "matches(%s): golden is %dx%d, the grab is %dx%d; wrote %s",
                       golden_path.c_str(), gw, gh, w, h, actual.c_str());
        return false;
    }

    int                   different = 0;
    std::vector<uint8_t>  diff(rgba.size());
    for (size_t i = 0; i + 3 < rgba.size(); i += 4)
    {
        const double d   = pixel_distance(&rgba[i], &golden[i]);
        const bool   bad = d > opts.tolerance;
        if (bad)
            ++different;
        // A faded copy of the golden, with a bad pixel painted solid red, so
        // the shape of the mismatch reads at a glance.
        if (bad)
        {
            diff[i] = 255;
            diff[i + 1] = 0;
            diff[i + 2] = 0;
        }
        else
        {
            diff[i]     = (uint8_t)(golden[i] / 4 + 96);
            diff[i + 1] = (uint8_t)(golden[i + 1] / 4 + 96);
            diff[i + 2] = (uint8_t)(golden[i + 2] / 4 + 96);
        }
        diff[i + 3] = 255;
    }
    if (different <= opts.max_px)
        return true;

    const std::string stem   = strip_ext(golden_path);
    const std::string actual = stem + ".actual.png";
    const std::string diffp  = stem + ".diff.png";
    write_png(actual, rgba, w, h);
    write_png(diffp, diff, w, h);
    dil::log_error("dil::test",
                   "matches(%s): %d px differ by more than %.3f (%d allowed); wrote %s and %s",
                   golden_path.c_str(), different, opts.tolerance, opts.max_px, actual.c_str(), diffp.c_str());
    return false;
}

} // namespace test
} // namespace dil
