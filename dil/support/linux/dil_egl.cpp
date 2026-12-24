#include "dil/support/linux/dil_egl.h"

#include "dil/runtime/dil_log.h"
#include "dil/support/linux/dil_dl_libs.h"

#include <string.h>

#ifndef EGL_PLATFORM_WAYLAND_KHR
#define EGL_PLATFORM_WAYLAND_KHR 0x31D8
#endif
#ifndef EGL_PLATFORM_X11_KHR
#define EGL_PLATFORM_X11_KHR 0x31D5
#endif
#ifndef EGL_PLATFORM_SURFACELESS_MESA
#define EGL_PLATFORM_SURFACELESS_MESA 0x31DD
#endif

namespace dil {
namespace desktop {
namespace lx {
namespace egl {

namespace {
const dl::Egl* g_egl = nullptr;
}

void* get_proc(const char* name) { return g_egl && g_egl->ok ? (void*)g_egl->eglGetProcAddress(name) : nullptr; }
void* Context::proc(const char* name) { return get_proc(name); }

struct Surface
{
    EGLSurface s = EGL_NO_SURFACE;
};

struct Context::Impl
{
    const dl::Egl* e       = nullptr;
    EGLDisplay     display = EGL_NO_DISPLAY;
    EGLConfig      config  = nullptr;
    EGLContext     context = EGL_NO_CONTEXT;
    bool           gles    = false;
    bool           surfaceless_ctx = false;   // EGL_KHR_surfaceless_context
    EGLint         visual  = 0;
    Platform       platform = Platform::Surfaceless;
    bool           have_damage = false;
    EGLBoolean (*swap_with_damage)(EGLDisplay, EGLSurface, EGLint*, EGLint) = nullptr;
    // P14: the buffer's age, and the damage region set before drawing.
    bool           buffer_age = false;
    EGLBoolean (*set_damage_region)(EGLDisplay, EGLSurface, EGLint*, EGLint) = nullptr;
};

Context::Context() : d(new Impl) {}
Context::~Context()
{
    destroy();
    delete d;
}

bool Context::ok() const { return d->context != EGL_NO_CONTEXT; }
bool Context::gles() const { return d->gles; }
uint32_t Context::native_visual() const { return (uint32_t)d->visual; }

const char* Context::vendor() const
{
    return d->display == EGL_NO_DISPLAY ? "" : d->e->eglQueryString(d->display, EGL_VENDOR);
}

namespace {

bool choose(Context::Impl* d, bool gles, bool need_window)
{
    const dl::Egl& e = *d->e;
    const EGLint attrs[] = {
        EGL_SURFACE_TYPE, (EGLint)(need_window ? EGL_WINDOW_BIT : EGL_PBUFFER_BIT),
        EGL_RENDERABLE_TYPE, gles ? EGL_OPENGL_ES3_BIT : EGL_OPENGL_BIT,
        EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8,
        EGL_NONE
    };
    EGLint n = 0;
    EGLConfig cfg[64];
    if (!e.eglChooseConfig(d->display, attrs, cfg, 64, &n) || n < 1)
        return false;
    // The first with an exact 8888 layout: eglChooseConfig sorts by "at least", and a 10-bit config
    // would come first on a wide-gamut display.
    for (EGLint i = 0; i < n; ++i)
    {
        EGLint r = 0, g = 0, b = 0, a = 0;
        e.eglGetConfigAttrib(d->display, cfg[i], EGL_RED_SIZE, &r);
        e.eglGetConfigAttrib(d->display, cfg[i], EGL_GREEN_SIZE, &g);
        e.eglGetConfigAttrib(d->display, cfg[i], EGL_BLUE_SIZE, &b);
        e.eglGetConfigAttrib(d->display, cfg[i], EGL_ALPHA_SIZE, &a);
        if (r == 8 && g == 8 && b == 8 && a == 8)
        {
            d->config = cfg[i];
            e.eglGetConfigAttrib(d->display, d->config, EGL_NATIVE_VISUAL_ID, &d->visual);
            return true;
        }
    }
    d->config = cfg[0];
    e.eglGetConfigAttrib(d->display, d->config, EGL_NATIVE_VISUAL_ID, &d->visual);
    return true;
}

} // namespace

bool Context::create(Platform platform, void* native_display)
{
    const dl::Egl& e = dl::Egl::get();
    if (!e.ok)
        return false;
    g_egl       = &e;
    d->e        = &e;
    d->platform = platform;

    // The platform display (EGL 1.5, or the EXT entry point), so Mesa knows it is a Wayland or an X11
    // connection and not a guess from the pointer.
    EGLenum plat = platform == Platform::Wayland ? EGL_PLATFORM_WAYLAND_KHR
                 : platform == Platform::X11     ? EGL_PLATFORM_X11_KHR
                                                 : EGL_PLATFORM_SURFACELESS_MESA;
    if (e.eglGetPlatformDisplay)
        d->display = e.eglGetPlatformDisplay(plat, native_display, nullptr);
    if (d->display == EGL_NO_DISPLAY)
    {
        typedef EGLDisplay (*PFN)(EGLenum, void*, const EGLint*);
        if (PFN f = (PFN)e.eglGetProcAddress("eglGetPlatformDisplayEXT"))
            d->display = f(plat, native_display, nullptr);
    }
    if (d->display == EGL_NO_DISPLAY && platform != Platform::Surfaceless)
        d->display = e.eglGetDisplay((EGLNativeDisplayType)native_display);
    if (d->display == EGL_NO_DISPLAY)
    {
        dil::log_error("dil", "EGL: no display (error 0x%x)", (unsigned)e.eglGetError());
        return false;
    }
    EGLint major = 0, minor = 0;
    if (!e.eglInitialize(d->display, &major, &minor))
    {
        dil::log_error("dil", "EGL: eglInitialize failed (error 0x%x)", (unsigned)e.eglGetError());
        d->display = EGL_NO_DISPLAY;
        return false;
    }
    const char* ext = e.eglQueryString(d->display, EGL_EXTENSIONS);
    d->surfaceless_ctx = ext && strstr(ext, "EGL_KHR_surfaceless_context") != nullptr;

    const bool need_window = platform != Platform::Surfaceless;
    // Desktop OpenGL 3.3 core first.
    for (int pass = 0; pass < 2 && d->context == EGL_NO_CONTEXT; ++pass)
    {
        const bool gles = pass == 1;
        if (!e.eglBindAPI(gles ? EGL_OPENGL_ES_API : EGL_OPENGL_API))
            continue;
        if (!choose(d, gles, need_window))
            continue;
        const EGLint desktop[] = { EGL_CONTEXT_MAJOR_VERSION, 3, EGL_CONTEXT_MINOR_VERSION, 3,
                                   EGL_CONTEXT_OPENGL_PROFILE_MASK, EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT, EGL_NONE };
        const EGLint es3[]     = { EGL_CONTEXT_MAJOR_VERSION, 3, EGL_NONE };
        d->context = e.eglCreateContext(d->display, d->config, EGL_NO_CONTEXT, gles ? es3 : desktop);
        d->gles    = gles;
    }
    if (d->context == EGL_NO_CONTEXT)
    {
        dil::log_error("dil", "EGL: no OpenGL 3.3 or OpenGL ES 3 context (error 0x%x)", (unsigned)e.eglGetError());
        return false;
    }
    typedef EGLBoolean (*SwapDamage)(EGLDisplay, EGLSurface, EGLint*, EGLint);
    d->swap_with_damage = (SwapDamage)e.eglGetProcAddress("eglSwapBuffersWithDamageKHR");
    if (!d->swap_with_damage)
        d->swap_with_damage = (SwapDamage)e.eglGetProcAddress("eglSwapBuffersWithDamageEXT");
    {
        const char* exts = e.eglQueryString(d->display, EGL_EXTENSIONS);
        auto has = [&](const char* n) { return exts && strstr(exts, n) != nullptr; };
        d->buffer_age = has("EGL_EXT_buffer_age") || has("EGL_KHR_partial_update");
        if (has("EGL_KHR_partial_update"))
            d->set_damage_region = (SwapDamage)e.eglGetProcAddress("eglSetDamageRegionKHR");
        if (!has("EGL_KHR_swap_buffers_with_damage") && !has("EGL_EXT_swap_buffers_with_damage"))
            d->swap_with_damage = nullptr;
    }
    dil::log_info("dil", "EGL %d.%d (%s), %s context", (int)major, (int)minor, vendor(),
                  d->gles ? "OpenGL ES 3" : "OpenGL 3.3 core");
    return true;
}

// A new context in place of one that was lost, on the same display and config: the window surfaces
// made on them stay good. Nothing is current afterwards.
bool Context::renew()
{
    if (!d->e || d->display == EGL_NO_DISPLAY)
        return false;
    const dl::Egl& e = *d->e;
    e.eglMakeCurrent(d->display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
    if (d->context != EGL_NO_CONTEXT)
        e.eglDestroyContext(d->display, d->context);
    d->context = EGL_NO_CONTEXT;
    if (!e.eglBindAPI(d->gles ? EGL_OPENGL_ES_API : EGL_OPENGL_API))
        return false;
    const EGLint desktop[] = { EGL_CONTEXT_MAJOR_VERSION, 3, EGL_CONTEXT_MINOR_VERSION, 3,
                               EGL_CONTEXT_OPENGL_PROFILE_MASK, EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT, EGL_NONE };
    const EGLint es3[]     = { EGL_CONTEXT_MAJOR_VERSION, 3, EGL_NONE };
    d->context = e.eglCreateContext(d->display, d->config, EGL_NO_CONTEXT, d->gles ? es3 : desktop);
    if (d->context == EGL_NO_CONTEXT)
        dil::log_error("dil", "EGL: no new context after a lost one (error 0x%x)", (unsigned)e.eglGetError());
    return d->context != EGL_NO_CONTEXT;
}

void Context::destroy()
{
    if (!d->e || d->display == EGL_NO_DISPLAY)
        return;
    d->e->eglMakeCurrent(d->display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
    if (d->context != EGL_NO_CONTEXT)
        d->e->eglDestroyContext(d->display, d->context);
    d->e->eglTerminate(d->display);
    d->context = EGL_NO_CONTEXT;
    d->display = EGL_NO_DISPLAY;
}

Surface* Context::create_window(void* native_window)
{
    if (!ok())
        return nullptr;
    EGLSurface s = EGL_NO_SURFACE;
    // Wayland: native_window is the wl_egl_window*. X11: it points at the Window (an XID), which the
    // platform entry point takes by address and the legacy one by value.
    if (d->e->eglCreatePlatformWindowSurface)
        s = d->e->eglCreatePlatformWindowSurface(d->display, d->config, native_window, nullptr);
    if (s == EGL_NO_SURFACE)
    {
        EGLNativeWindowType nw = d->platform == Platform::X11 ? (EGLNativeWindowType)(*(unsigned long*)native_window)
                                                              : (EGLNativeWindowType)native_window;
        s = d->e->eglCreateWindowSurface(d->display, d->config, nw, nullptr);
    }
    if (s == EGL_NO_SURFACE)
    {
        dil::log_error("dil", "EGL: cannot make a window surface (error 0x%x)", (unsigned)d->e->eglGetError());
        return nullptr;
    }
    Surface* r = new Surface;
    r->s       = s;
    return r;
}

Surface* Context::create_pbuffer(int w, int h)
{
    if (!ok())
        return nullptr;
    // A pbuffer needs a pbuffer-capable config: pick one if the window one is not.
    EGLint types = 0;
    d->e->eglGetConfigAttrib(d->display, d->config, EGL_SURFACE_TYPE, &types);
    if (!(types & EGL_PBUFFER_BIT))
        return nullptr;
    const EGLint attrs[] = { EGL_WIDTH, w, EGL_HEIGHT, h, EGL_NONE };
    EGLSurface s = d->e->eglCreatePbufferSurface(d->display, d->config, attrs);
    if (s == EGL_NO_SURFACE)
        return nullptr;
    Surface* r = new Surface;
    r->s       = s;
    return r;
}

void Context::destroy_surface(Surface* s)
{
    if (!s)
        return;
    // Unbound only when it is the one bound: a popup's surface going in the middle of the main window's frame must
    // leave the main one current, or the rest of that frame draws into nothing and its swap commits no buffer (on
    // Wayland the frame callback asked for before it is then never answered, and the window never draws again).
    if (d->e->eglGetCurrentSurface(0x3059 /* EGL_DRAW */) == s->s || d->e->eglGetCurrentSurface(0x3056 /* EGL_READ */) == s->s)
        d->e->eglMakeCurrent(d->display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
    d->e->eglDestroySurface(d->display, s->s);
    delete s;
}

bool Context::make_current(Surface* s)
{
    if (!ok())
        return false;
    if (!s && !d->surfaceless_ctx)
        return false;
    return d->e->eglMakeCurrent(d->display, s ? s->s : EGL_NO_SURFACE, s ? s->s : EGL_NO_SURFACE, d->context) != EGL_FALSE;
}

bool Context::swap(Surface* s)
{
    if (!ok() || !s)
        return false;
    if (d->e->eglSwapBuffers(d->display, s->s))
        return true;
    return d->e->eglGetError() != EGL_CONTEXT_LOST;
}

int Context::buffer_age(Surface* s)
{
    if (!ok() || !s || !d->buffer_age)
        return 0;
    EGLint age = 0;
    if (!d->e->eglQuerySurface(d->display, s->s, 0x313D /* EGL_BUFFER_AGE_EXT */, &age))
        return 0;
    return age < 0 ? 0 : (int)age;
}

void Context::set_damage(Surface* s, const int* r)
{
    if (!ok() || !s || !d->set_damage_region || !r)
        return;
    EGLint rect[4] = { r[0], r[1], r[2], r[3] };
    d->set_damage_region(d->display, s->s, rect, 1);
}

bool Context::swap_damage(Surface* s, const int* r)
{
    if (!ok() || !s)
        return false;
    if (!r || !d->swap_with_damage)
        return swap(s);
    EGLint rect[4] = { r[0], r[1], r[2], r[3] };
    if (d->swap_with_damage(d->display, s->s, rect, 1))
        return true;
    return d->e->eglGetError() != EGL_CONTEXT_LOST;
}

void Context::set_swap_interval(int n)
{
    if (ok())
        d->e->eglSwapInterval(d->display, n);
}

} // namespace egl
} // namespace lx
} // namespace desktop
} // namespace dil
