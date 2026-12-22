// The libraries the Linux host loads at run time, one function list each (dil_dl.h).
// The names are the system headers' own, so each member's type is checked against the
// prototype the sysroot declares (a typo fails the build).
#pragma once

#include "dil/support/dil_dl.h"

#include <wayland-client-core.h>
#include <wayland-cursor.h>
#include <wayland-egl-core.h>
#include <xkbcommon/xkbcommon-compose.h>
#include <xkbcommon/xkbcommon-x11.h>
#include <xkbcommon/xkbcommon.h>

#include <fontconfig/fontconfig.h>

#include <EGL/egl.h>
#include <EGL/eglext.h>

// libdecor: vendored header (dil/third_party/libdecor), the library is optional.
#include "dil/third_party/libdecor/libdecor.h"

namespace dil {
namespace dl {

// F: required, O: optional (null when this libwayland / libxkbcommon is older).
#define DIL_FNS_WAYLAND_CLIENT(F, O)                                                          \
    F(wl_display_connect) F(wl_display_connect_to_fd) F(wl_display_disconnect)               \
    F(wl_display_get_fd) F(wl_display_dispatch) F(wl_display_dispatch_pending)               \
    F(wl_display_dispatch_queue) F(wl_display_dispatch_queue_pending) F(wl_display_flush)    \
    F(wl_display_roundtrip) F(wl_display_roundtrip_queue) F(wl_display_prepare_read)         \
    F(wl_display_prepare_read_queue) F(wl_display_read_events) F(wl_display_cancel_read)     \
    F(wl_display_get_error) F(wl_display_create_queue) F(wl_event_queue_destroy)             \
    F(wl_proxy_add_listener) F(wl_proxy_destroy) F(wl_proxy_set_user_data)                   \
    F(wl_proxy_get_user_data) F(wl_proxy_get_version) F(wl_proxy_get_id)                     \
    F(wl_proxy_marshal_array) F(wl_proxy_marshal_array_constructor)                          \
    F(wl_proxy_marshal_array_constructor_versioned) F(wl_proxy_set_queue)                    \
    F(wl_proxy_create_wrapper) F(wl_proxy_wrapper_destroy)
DIL_DL_LIBRARY(WaylandClient, DIL_FNS_WAYLAND_CLIENT, "libwayland-client.so.0")

#define DIL_FNS_WAYLAND_CURSOR(F, O)                                                          \
    F(wl_cursor_theme_load) F(wl_cursor_theme_destroy) F(wl_cursor_theme_get_cursor)         \
    F(wl_cursor_image_get_buffer)
DIL_DL_LIBRARY(WaylandCursor, DIL_FNS_WAYLAND_CURSOR, "libwayland-cursor.so.0")

#define DIL_FNS_WAYLAND_EGL(F, O)                                                             \
    F(wl_egl_window_create) F(wl_egl_window_destroy) F(wl_egl_window_resize)
DIL_DL_LIBRARY(WaylandEgl, DIL_FNS_WAYLAND_EGL, "libwayland-egl.so.1")

#define DIL_FNS_XKB(F, O)                                                                     \
    F(xkb_context_new) F(xkb_context_unref) F(xkb_keymap_new_from_string)                    \
    F(xkb_keymap_unref) F(xkb_state_new) F(xkb_state_unref) F(xkb_state_update_mask)         \
    F(xkb_state_key_get_syms) F(xkb_state_key_get_utf8) F(xkb_state_key_get_one_sym)         \
    F(xkb_state_mod_name_is_active) F(xkb_keymap_key_repeats) F(xkb_keymap_new_from_names)   \
    F(xkb_state_key_get_layout) F(xkb_keymap_key_get_syms_by_level) F(xkb_keysym_to_utf32) F(xkb_keysym_get_name)                \
    F(xkb_compose_table_new_from_locale) F(xkb_compose_table_unref)                          \
    F(xkb_compose_state_new) F(xkb_compose_state_unref) F(xkb_compose_state_feed)            \
    F(xkb_compose_state_get_status) F(xkb_compose_state_get_utf8)                            \
    F(xkb_compose_state_get_one_sym) F(xkb_compose_state_reset)
DIL_DL_LIBRARY(Xkb, DIL_FNS_XKB, "libxkbcommon.so.0")

// (The extension entry points -- eglGetPlatformDisplayEXT, eglSwapBuffersWithDamageKHR -- have no
// prototypes in the headers; dil_egl.cpp asks eglGetProcAddress for them.)
// fontconfig answers "which file is the sans-serif at weight 600" and "which font has this code point".
#define DIL_FNS_FONTCONFIG(F, O)                                                              \
    F(FcInit) F(FcPatternCreate) F(FcPatternDestroy) F(FcPatternAddString)                    \
    F(FcPatternAddInteger) F(FcPatternAddBool) F(FcPatternAddCharSet)                         \
    F(FcConfigSubstitute) F(FcDefaultSubstitute) F(FcFontMatch) F(FcFontSort)                 \
    F(FcFontSetDestroy) F(FcPatternGetString) F(FcPatternGetInteger) F(FcPatternGetCharSet)   \
    F(FcCharSetCreate) F(FcCharSetAddChar) F(FcCharSetDestroy) F(FcCharSetHasChar)
DIL_DL_LIBRARY(Fontconfig, DIL_FNS_FONTCONFIG, "libfontconfig.so.1")

// libdecor draws the window frame on compositors with no server-side decorations (GNOME).
#define DIL_FNS_LIBDECOR(F, O)                                                                \
    F(libdecor_new) F(libdecor_unref) F(libdecor_get_fd) F(libdecor_dispatch)                \
    F(libdecor_decorate) F(libdecor_frame_unref) F(libdecor_frame_set_title)                 \
    F(libdecor_frame_set_app_id) F(libdecor_frame_set_min_content_size)                      \
    F(libdecor_frame_set_max_content_size)                                                   \
    F(libdecor_frame_map) F(libdecor_frame_commit) F(libdecor_frame_set_maximized)           \
    F(libdecor_frame_unset_maximized) F(libdecor_frame_set_fullscreen)                       \
    F(libdecor_frame_unset_fullscreen) F(libdecor_frame_set_minimized)                       \
    F(libdecor_frame_close) F(libdecor_frame_get_xdg_toplevel) F(libdecor_frame_set_parent)  \
    F(libdecor_frame_show_window_menu) F(libdecor_frame_move) F(libdecor_frame_resize)       \
    F(libdecor_state_new) F(libdecor_state_free) F(libdecor_frame_is_floating)               \
    F(libdecor_configuration_get_content_size) F(libdecor_configuration_get_window_state)    \
    O(libdecor_frame_set_visibility) O(libdecor_set_handle_application_cursor)                \
    O(libdecor_frame_get_xdg_surface) O(libdecor_frame_translate_coordinate)
DIL_DL_LIBRARY(Libdecor, DIL_FNS_LIBDECOR, "libdecor-0.so.0")

// xkbcommon-x11: the X server's own keymap (the user's layout), over an xcb connection.
#define DIL_FNS_XKB_X11(F, O)                                                                 \
    F(xkb_x11_setup_xkb_extension) F(xkb_x11_get_core_keyboard_device_id)                    \
    F(xkb_x11_keymap_new_from_device) F(xkb_x11_state_new_from_device)
DIL_DL_LIBRARY(XkbX11, DIL_FNS_XKB_X11, "libxkbcommon-x11.so.0")

// EGL: the loader of every other GL entry point (eglGetProcAddress). libEGL.so.1 is libglvnd's
// dispatcher on a normal desktop and finds the vendor's driver itself.
#define DIL_FNS_EGL(F, O)                                                                     \
    F(eglGetProcAddress) F(eglGetError) F(eglInitialize) F(eglTerminate) F(eglBindAPI)        \
    F(eglChooseConfig) F(eglGetConfigAttrib) F(eglCreateContext) F(eglDestroyContext)         \
    F(eglCreateWindowSurface) F(eglCreatePbufferSurface) F(eglDestroySurface)                 \
    F(eglMakeCurrent) F(eglSwapBuffers) F(eglSwapInterval) F(eglQueryString)                  \
    F(eglGetCurrentContext) F(eglGetCurrentSurface) F(eglGetDisplay) F(eglQuerySurface)       \
    O(eglGetPlatformDisplay) O(eglCreatePlatformWindowSurface)
DIL_DL_LIBRARY(Egl, DIL_FNS_EGL, "libEGL.so.1", "libEGL.so")

} // namespace dl
} // namespace dil
