// dil::platform -- what an app's C++ asks of the system it runs on, once, for
// every platform.
//
// An app that shares a file, keeps its data somewhere, asks for a permission or
// follows the system language used to reach for dil::android:: directly, which
// is a JNI call on a phone and cannot be compiled anywhere else. These calls
// have one spelling, and a backend per platform behind it:
//
//   Android   dil/platform/dil_platform_android.cpp  -- forwards to dil::android
//   Windows   dil/platform/dil_platform_desktop.cpp  -- known folders, the
//                                                        shell, the user locale
//   other     the same file, XDG directories
//
// The namespace is the one dil_screen.h and dil_pick.h already fill with the
// platform's hooks (full screen, keep-awake, vibrate, permissions, the file
// pickers, standard locations); those are part of this API and are not
// repeated. What this header adds is what they did not have.
//
// What stays Android-only, and why, all in dil/support/dil_android.h:
//   jni_thread(), dex_class(), activity()   JNI and the activity are Android's
//   query_handlers(), handler_label(),      the "open with" handler list is the
//   open_file(...package, activity)         package manager's; Windows has one
//                                           default handler per type
//   hold_key(), finish_keys(), immersive()  the host's own input plumbing
//   content_uri_for(), the FileProvider     a Windows path is already a path
#pragma once

#include <functional>
#include <string>
#include <vector>

#include "dil/runtime/dil_pick.h"
#include "dil/runtime/dil_screen.h"

namespace dil {
namespace platform {

//-----------------------------------------------------------------------------
// Where the app keeps its things
//-----------------------------------------------------------------------------
//
// All three are absolute, use the platform's own separator, and are created on
// first ask (a caller can write into them at once). Empty only when the
// platform could not say (Android before the activity exists).
//
//   Android   the activity's internalDataPath ("/data/user/0/<pkg>/files"),
//             its getCacheDir(), getExternalFilesDir(null)
//   Windows   %LOCALAPPDATA%\<app id>\files, ...\cache; external is files
//   other     $XDG_DATA_HOME/<app id>, $XDG_CACHE_HOME/<app id>

// Persistent data of the app's own: databases, settings, downloads it keeps.
std::string files_dir();

// Data the app can rebuild; the system may clear it.
std::string cache_dir();

// Storage another program can see. On a desktop there is no such place and it is
// files_dir().
std::string external_dir();

// The app's identity: the Android package, the Windows manifest's `id` (which
// also names the data folder). A host with neither uses the executable's name.
std::string app_id();

// Set by a host that knows better than the executable's name (the Windows
// host, from WindowsManifest.json). Before anything asks for a directory.
void set_app_id(const std::string& id);

// The arguments the app was started with, after the program's own name, as
// UTF-8: what a start-at-login entry passed (--tray), or a file to open. The
// system's own record of them (CommandLineToArgvW, /proc/self/cmdline,
// _NSGetArgv), so any code may ask, not only the one that had main()'s argv.
// Empty on Android and iOS, where an app is not started with arguments.
std::vector<std::string> arguments();

//-----------------------------------------------------------------------------
// The system language
//-----------------------------------------------------------------------------

// "ll_CC" ("pt_BR"), or "ll" when the system names no country. Empty when it
// cannot be read.
std::string system_locale();

// Called on the frame thread when the person changes the system language while
// the app runs. Not called for the value the app starts with.
void set_locale_hook(void (*hook)(const std::string& locale));

// The person's languages, most preferred first, as BCP 47 tags ("pt-BR",
// "en-US"): Android's LocaleList, Windows' preferred UI languages, Apple's
// preferred languages, $LANGUAGE then $LC_ALL/$LC_MESSAGES/$LANG on Linux.
// Empty when the system says nothing.
std::vector<std::string> system_locales();

// Beside the app's one hook: called on the frame thread after the list
// changes. What dil::i18n follows the system with; at most eight.
void add_locale_listener(void (*fn)());

//-----------------------------------------------------------------------------
// Handing a file to another program
//-----------------------------------------------------------------------------

// The system's share UI for a file under files_dir() ("backup/x.db"): the
// chooser on Android, the shell on Windows (its share UI where the OS has one,
// otherwise the file selected in Explorer). False when nothing could be shown.
// `title` empty picks the platform's own wording.
bool share_file(const std::string& path_under_files_dir, const std::string& mime_type,
                const std::string& title = "");

// Whether the device runs on external power (a charger, a dock, a desktop with
// no battery) and how full its battery is: Android's sticky BATTERY_CHANGED
// broadcast, Windows' GetSystemPowerStatus, Linux's /sys/class/power_supply.
// `known` false where the platform cannot say (then `plugged` is true: a
// caller holding work back until the device is plugged in must not hold it
// for ever). Cheap enough to ask before each background run.
struct Power
{
    bool known   = false;
    bool plugged = true;
    int  level   = -1;     // 0..100, -1 when there is no battery or it cannot say
};
Power power();

//-----------------------------------------------------------------------------
// The screen under the pointer, and a word before there is a window
//-----------------------------------------------------------------------------
//
// Windows and Linux only; defined by those hosts' backends. All three may be
// called before Application::run().

// In physical pixels, on the virtual desktop.
struct ScreenRect
{
    int x = 0, y = 0, w = 0, h = 0;
};

// The screen the pointer is on. False when the system does not say: under
// Wayland an app cannot know where the pointer is until its window has it.
bool pointer_screen(ScreenRect& out);

// The app's main window opens on this screen, so that full screen takes it.
// Windows and X11. Under Wayland the compositor picks, and this does nothing.
void start_on_screen(const ScreenRect& screen);

// A message and an OK button, for when there is no window to show it in; blocks
// until dismissed. Windows: a message box. Linux: zenity or kdialog when there
// is one; the text always goes to stderr as well.
void message_box(const std::string& title, const std::string& text);

// The share UI for text: ACTION_SEND text/plain on Android, the share UI with
// the text on Windows. False when nothing could be shown (a desktop without a
// share UI).
bool share_text(const std::string& text, const std::string& title = "");

// Several files under files_dir() in one share, with text beside them when
// `text` is not empty: ACTION_SEND_MULTIPLE (ACTION_SEND for one) on Android,
// the share UI with every file on Windows. `mime_type` covers them all
// ("audio/mpeg", or "*/*" for a mix). Android hands the files out through
// dil_app(... FILE_PROVIDER). A desktop without a multi-item share UI takes one
// file and no text through share_file()'s way, and refuses more.
bool share_files(const std::vector<std::string>& paths_under_files_dir, const std::string& mime_type,
                 const std::string& text = "", const std::string& title = "");

//-----------------------------------------------------------------------------
// Permissions
//-----------------------------------------------------------------------------
//
// has_permission() and the (names, count) request_permissions() are in
// dil_screen.h. This adds the form with an answer: `done` runs on the frame
// thread with whether every permission is granted. The names are the manifest's
// own ("android.permission.RECORD_AUDIO"); a platform with no permission model
// (Windows desktop apps) grants them all, and `done` runs before the call
// returns. `done` may be empty.
void request_permissions(const std::vector<std::string>& names,
                         std::function<void(bool all_granted)> done);

//-----------------------------------------------------------------------------
// Files the system asks the app to open
//-----------------------------------------------------------------------------
//
// A double-click in Explorer, "Open with", a second launch with a file on its
// command line (a single-instance app forwards it to the first). The hook runs
// on the frame thread. A file that arrives before the app has set a hook is kept
// and handed over the moment it does.
void set_open_file_hook(void (*hook)(const std::string& path));

// For hosts: a file arrived.
void deliver_open_file(const std::string& path);

//-----------------------------------------------------------------------------
// For hosts
//-----------------------------------------------------------------------------

// The desktop host's: the share UI for a file, by absolute path. Set by the
// Windows services (dil_platform_win32.h); without one share_file() shows the
// file in the shell.
void set_share_hook(bool (*hook)(const std::string& absolute_path, const std::string& mime_type,
                                 const std::string& title));

// The desktop host's: the share UI for text and any number of files (absolute
// paths), either may be empty. Set by the Windows services; share_text() and
// share_files() use it when it is there.
void set_share_items_hook(bool (*hook)(const std::string& text, const std::vector<std::string>& absolute_paths,
                                       const std::string& mime_type, const std::string& title));

// The desktop host's: the system language may have changed (WM_SETTINGCHANGE,
// "intl"). Re-reads it and calls the hook if it moved. Android's host learns
// this from its configuration change and never calls it.
void locale_changed();

} // namespace platform
} // namespace dil
