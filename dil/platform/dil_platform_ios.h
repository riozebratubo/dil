// dil::platform on the iPhone and iPad: the system's services behind dil_platform.h's hooks, the
// counterpart of dil_platform_macos.h.
//
//   pickers         UIDocumentPickerViewController: open copies the file into the sandbox (and to `dest_path`),
//                   save exports a copy; no security-scoped bookmark is kept
//   share           UIActivityViewController, anchored at the top middle of the view on an iPad (a popover)
//   camera          UIImagePickerController's one-shot; where there is no camera (the simulator) or no usage
//                   string, PHPickerViewController -- which needs no permission -- picks a photo instead
//   permissions     TCC: camera, microphone, photo library, Bluetooth and notifications prompt (their usage
//                   strings come from IosManifest.json); every other Android permission name is granted
//   folders         standard_locations() through NSSearchPathForDirectoriesInDomains
//   secrets         dil::secret on the Keychain (generic passwords, service = the bundle id, Q13)
//   haptics         UIImpactFeedbackGenerator, behind Platform.vibrate
//
// Open-with is the UIKit layer's (scene:openURLContexts:), keep-awake and full screen the host's.
#pragma once

#include <string>

namespace dil {
namespace platform {
namespace ios {

// Installs the hooks. Once, before the first frame.
void install();

} // namespace ios
} // namespace platform

namespace secret {
bool ios_available();
bool ios_seal(const std::string& key_name, const std::string& plain, std::string& sealed);
bool ios_open(const std::string& key_name, const std::string& sealed, std::string& plain);
} // namespace secret

} // namespace dil
