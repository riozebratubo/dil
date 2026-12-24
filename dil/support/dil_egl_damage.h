// dil_egl_damage.h -- partial redraw (P14) on EGL, the parts every EGL host shares.
//
// The Android host calls EGL directly and the Linux one through a table of
// dlopen()ed entries, so the calls themselves stay each one's own; what was
// written twice around them is here once: which of a display's extensions give
// the buffer's age, the damage region and the swap with damage, and the frame's
// rectangle the way EGL counts it. Header only, and free of EGL's own headers.
#pragma once

#include <math.h>
#include <string.h>

#include "dil/render/dil_draw.h"

namespace dil {
namespace egl_damage {

// Whether the extension list `exts` (eglQueryString(d, EGL_EXTENSIONS)) names
// `name` -- as a whole word: EGL_KHR_partial_update is not found in a list that
// has only a longer name starting with it.
inline bool has_extension(const char* exts, const char* name)
{
    if (!exts || !name || !*name)
        return false;
    const size_t n = strlen(name);
    for (const char* at = strstr(exts, name); at; at = strstr(at + 1, name))
        if ((at == exts || at[-1] == ' ') && (at[n] == ' ' || at[n] == 0))
            return true;
    return false;
}

// EGL_BUFFER_AGE_EXT; KHR_partial_update brings the same query (EGL_BUFFER_AGE_KHR).
constexpr int kBufferAgeAttribute = 0x313D;

// What a display's extensions allow, and the entry points to look up for it
// (eglGetProcAddress); null where there is none.
struct Caps
{
    bool        age       = false;     // the surface says how old its buffer is
    const char* set_proc  = nullptr;   // eglSetDamageRegionKHR: what the driver may leave as it was
    const char* swap_proc = nullptr;   // eglSwapBuffersWithDamageKHR / EXT: what the compositor redraws
};

inline Caps caps(const char* exts)
{
    Caps c;
    const bool partial = has_extension(exts, "EGL_KHR_partial_update");
    c.age       = partial || has_extension(exts, "EGL_EXT_buffer_age");
    c.set_proc  = partial ? "eglSetDamageRegionKHR" : nullptr;
    c.swap_proc = has_extension(exts, "EGL_KHR_swap_buffers_with_damage")   ? "eglSwapBuffersWithDamageKHR"
                  : has_extension(exts, "EGL_EXT_swap_buffers_with_damage") ? "eglSwapBuffersWithDamageEXT"
                                                                            : nullptr;
    return c;
}

// Rectangle `r` of a frame fb_h rows high, as EGL and glScissor take it: x, y
// (rows counted from the bottom), width, height -- whole pixels, rounded outward.
inline void rect(const dil::ClipRect& r, int fb_h, int out[4])
{
    out[0] = (int)floorf(r.x0);
    out[1] = fb_h - (int)ceilf(r.y1);
    out[2] = (int)ceilf(r.x1) - out[0];
    out[3] = (int)ceilf(r.y1) - (int)floorf(r.y0);
}

} // namespace egl_damage
} // namespace dil
