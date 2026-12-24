// EGL for the Linux host, through dlopen (dil_dl_libs.h): one display, one config and one context
// -- desktop OpenGL 3.3 core, or OpenGL ES 3 where that is all the driver offers -- and any number of
// window surfaces on them, on Wayland (wl_egl_window), X11 (a Window) or none at all (the headless
// test runs: Mesa's surfaceless platform, with llvmpipe).
#pragma once

#include <stdint.h>

namespace dil {
namespace desktop {
namespace lx {
namespace egl {

enum class Platform { Wayland, X11, Surfaceless };

struct Surface;   // an EGLSurface

class Context
{
public:
    Context();
    ~Context();

    // `native_display` is the wl_display* or the X11 Display*; null for Surfaceless. False, with why
    // logged, when there is no EGL, no display, no config or no context.
    bool create(Platform platform, void* native_display);
    void destroy();
    // After EGL_CONTEXT_LOST: a new context on the same display and config; the surfaces stay. False
    // when none could be made.
    bool renew();

    bool ok() const;
    bool gles() const;             // the context is OpenGL ES 3, not desktop GL 3.3
    uint32_t native_visual() const;   // EGL_NATIVE_VISUAL_ID of the config (the X11 window needs it)

    // A window surface on a native window (wl_egl_window* / X11 Window). Null on failure.
    Surface* create_window(void* native_window);
    // An offscreen surface for a context that has no window (Surfaceless, or a size query).
    Surface* create_pbuffer(int w, int h);
    void     destroy_surface(Surface* s);

    // Makes the context current on this thread with `s` (null: no surface -- surfaceless).
    bool make_current(Surface* s);
    // Presents. False when the context was lost (EGL_CONTEXT_LOST): the host rebuilds.
    bool swap(Surface* s);

    // Partial redraw (P14). How many frames ago the buffer about to be drawn was
    // drawn (EGL_EXT_buffer_age / KHR_partial_update), 0 when unknown -- draw it all.
    int  buffer_age(Surface* s);
    // KHR_partial_update: what this frame may change, before anything is drawn. `r` is x, y, w, h
    // with y from the bottom, as GL counts. Nothing without the extension.
    void set_damage(Surface* s, const int* r);
    // Presents saying only `r` changed (swap_buffers_with_damage); a plain swap without it.
    bool swap_damage(Surface* s, const int* r);
    void set_swap_interval(int n);
    // eglGetProcAddress, for dil_gl.cpp's set_gl_loader().
    static void* proc(const char* name);

    const char* vendor() const;    // "Mesa ... llvmpipe": for the first-frame log

    struct Impl;   // public so the .cpp's helpers can name it; opaque all the same

private:
    Impl* d;
};

// The context's own pointer for `dil::gpu::set_gl_loader()`: the function above, as a plain function.
void* get_proc(const char* name);

} // namespace egl
} // namespace lx
} // namespace desktop
} // namespace dil
