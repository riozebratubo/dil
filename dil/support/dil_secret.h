// dil::secret -- a small secret (a password, a token) sealed with a key the
// platform keeps, so that what an app stores on disk is useless without this
// device's own cooperation.
//
//   Android   AES-256-GCM under a key generated inside AndroidKeyStore, which
//             never leaves it (hardware-backed where the phone has the
//             hardware). One key per `key_name`, made on first use. Needs
//             API 23 and DIL's embedded dex (dil.DilSecret); without either,
//             available() is false. Works in a process with no activity too
//             (a background job, a foreground service): the headless
//             Context is enough.
//   Windows   DPAPI (CryptProtectData), bound to the signed-in user, with
//             `key_name` as additional entropy.
//   Linux     the Secret Service (the desktop's keyring), over D-Bus.
//   macOS     the Keychain: a generic password under the bundle id; the blob
//             is only its name.
//   elsewhere Not available.
//
// What a sealed blob survives is the platform's rule, not DIL's: on Android an
// uninstall, "clear data" or a keystore reset destroys the key, and every blob
// sealed with it then fails to open. An app has to treat a failed open as
// "ask the person again", never as corruption.
//
// Any thread. Not free -- on Android each call is a few JNI calls and a
// keystore round trip -- so seal once when the value changes, not per use.

#pragma once

#include <string>

namespace dil {
namespace secret {

bool available();

// `sealed` receives an opaque blob to store; false (and `sealed` untouched)
// when the platform could not do it.
//
// One secret per key_name: where the blob is only a name for an entry the
// platform keeps (the Linux keyring, the macOS Keychain), sealing a key_name
// again removes its earlier entry, so an older blob for it no longer opens.
// Store the new blob in place of the old one. (Android's and Windows' blobs
// carry the secret themselves; an old one still opens there.)
bool seal(const std::string& key_name, const std::string& plain, std::string& sealed);

// The inverse; false when the blob is not one this device's key sealed.
bool open(const std::string& key_name, const std::string& sealed, std::string& plain);

} // namespace secret
} // namespace dil
