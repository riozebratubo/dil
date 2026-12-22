// DIL - a typed dlopen() loader.
//
// The Linux binary links only libc, libm, libdl, libpthread and librt. Wayland, X11,
// xkbcommon, EGL, Vulkan, libdecor, libcurl, fontconfig and ALSA are opened at run time, so a
// machine without one still starts the app: the matching feature is absent, said once in
// the log, and nothing else changes.
//
// A library is a list of its functions, written once, in the library's own header's terms:
//
//     #define DIL_FNS_XKB(F, O)                         \
//         F(xkb_context_new) F(xkb_context_unref) ...    \
//         O(xkb_keymap_key_get_mods_for_level)           // O: optional, may be null
//
//     DIL_DL_LIBRARY(Xkb, DIL_FNS_XKB, "libxkbcommon.so.0")
//     ...
//     const dil::dl::Xkb& x = dil::dl::Xkb::get();
//     if (x.ok) x.xkb_context_new(XKB_CONTEXT_NO_FLAGS);
//
// Each member's type is decltype(&::name): the prototype in the system header (the sysroot's,
// Debian 11), so a typo or a changed signature fails the build and never reaches a user's machine.
// `ok` is true when the library opened and every required function
// resolved; `get()` loads on first use, under a lock (DIL is built with -fno-threadsafe-statics).
#pragma once

#include <dlfcn.h>
#include <stdio.h>

#include <mutex>

namespace dil {
namespace dl {

// Opens the first of `sonames` (a null-terminated list) that loads, RTLD_NOW | RTLD_LOCAL.
// Null when none does.
void* open_first(const char* const* sonames);

// Said once per library: "dil: libwayland-client absent (...)" -- the host degrades.
void log_absent(const char* what, const char* detail);

} // namespace dl
} // namespace dil

#define DIL_DL_MEMBER_REQ_(name) decltype(&::name) name = nullptr;
#define DIL_DL_MEMBER_OPT_(name) decltype(&::name) name = nullptr;
#define DIL_DL_LOAD_REQ_(name)                                                                 \
    if (!(name = reinterpret_cast<decltype(name)>(::dlsym(lib_, #name))))                      \
    {                                                                                          \
        ::dil::dl::log_absent(label, "no " #name);                                             \
        return false;                                                                          \
    }
#define DIL_DL_LOAD_OPT_(name) name = reinterpret_cast<decltype(name)>(::dlsym(lib_, #name));

// DIL_DL_LIBRARY(Struct, FUNCTION_LIST, soname...)
#define DIL_DL_LIBRARY(Struct, LIST, ...)                                                      \
    struct Struct                                                                              \
    {                                                                                          \
        LIST(DIL_DL_MEMBER_REQ_, DIL_DL_MEMBER_OPT_)                                           \
        bool  ok   = false;                                                                    \
        void* lib_ = nullptr;                                                                  \
        static const Struct& get()                                                             \
        {                                                                                      \
            static std::mutex m;                                                               \
            static Struct     s;                                                               \
            static bool       tried = false;                                                   \
            std::lock_guard<std::mutex> lock(m);                                               \
            if (!tried)                                                                        \
            {                                                                                  \
                tried = true;                                                                  \
                s.ok  = s.load_(#Struct);                                                      \
            }                                                                                  \
            return s;                                                                          \
        }                                                                                      \
        bool load_(const char* label)                                                          \
        {                                                                                      \
            static const char* const names[] = { __VA_ARGS__, nullptr };                       \
            lib_ = ::dil::dl::open_first(names);                                               \
            if (!lib_)                                                                         \
            {                                                                                  \
                ::dil::dl::log_absent(label, names[0]);                                        \
                return false;                                                                  \
            }                                                                                  \
            LIST(DIL_DL_LOAD_REQ_, DIL_DL_LOAD_OPT_)                                           \
            return true;                                                                       \
        }                                                                                      \
    };
