// dil::platform on the Mac: the system's services behind dil_platform.h's hooks (stage
// M8), the counterpart of dil_platform_linux.h (D-Bus and the portals) and dil_platform_win32.h.
//
//   pickers         NSOpenPanel / NSSavePanel, as sheets on the window
//   share           NSSharingServicePicker beside the window; Reveal in Finder when nothing is picked
//   camera          an AVFoundation one-shot: a second of frames for the exposure, the last one a JPEG
//   permissions     TCC: camera, microphone and Bluetooth prompt (their usage strings come from MacManifest.json);
//                   every other Android permission name is granted (Q14)
//   folders         standard_locations() through NSSearchPathForDirectoriesInDomains
//   secrets         dil::secret on the Keychain (generic passwords, service = the bundle id)
//   the menu bar    a DIL MenuBar as native NSMenu items (decision 10, M6)
//
// Open-with is the Cocoa layer's (application:openURLs:), keep-awake the Display's (an IOPMAssertion).
#pragma once

#include <string>
#include <vector>

namespace dil {
namespace desktop {
namespace mac {
class Display;
}
} // namespace desktop

namespace platform {
namespace macos {

// Installs the hooks, with `display`'s window as the parent of sheets and pickers. Once, after the window exists.
// `native_menus` false leaves a declared MenuBar drawn in the window (the preview, which shows a phone's screen).
void install(dil::desktop::mac::Display* display, bool native_menus = true);

// The menu bar's item `id` was chosen (the Cocoa layer's callback): the DIL MenuItem it stands for is triggered.
void menu_item_chosen(int id);

// The app's MenuBar changed (items, texts, enabled, checked): the native menus are built again on the next frame.
void menus_changed();

// Called once a frame by the host: rebuilds the native menus if the declared MenuBar changed.
void sync_menus();

} // namespace macos
} // namespace platform

namespace secret {
bool macos_available();
bool macos_seal(const std::string& key_name, const std::string& plain, std::string& sealed);
bool macos_open(const std::string& key_name, const std::string& sealed, std::string& plain);
} // namespace secret

} // namespace dil
