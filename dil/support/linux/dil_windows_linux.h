// `Window` elements as windows of their own on Linux: the shared module,
// dil/support/dil_desktop_windows.h (shared with the Mac's layer), under the names
// the Linux host and the preview use. Popups are windows of their own too (2026-10-27): an xdg_popup on
// Wayland, an override-redirect window on X11 (opaque there: no room for a shadow). DIL_INLINE_POPUPS=1
// keeps them inside the window they were opened from, as before.
#pragma once

#include "dil/support/dil_desktop_windows.h"
#include "dil/support/linux/dil_desktop_linux.h"

namespace dil {
namespace desktop {
namespace lx {

using host::NativeWin;
using host::install_window_elements;
using host::native_windows;
using host::reap_native_windows;
using host::prepare_native_window;
using host::native_window_size_pending;
using host::feed_native_window;
using host::native_scale;
using host::native_window_changed;
using host::native_window_presented;
using host::any_modal_open;
using host::input_blocked;
using host::sync_active;
using host::popups_see_through;

} // namespace lx
} // namespace desktop
} // namespace dil
