// dil::taskbar_progress -- a progress bar on the app's own button in the
// desktop's taskbar or dock: what a copy, a download or an export shows while
// the window is behind others or minimised.
//
//     dil::taskbar_progress::start();        // busy, no value yet: indeterminate
//     dil::taskbar_progress::set(40);        // 0..100
//     dil::taskbar_progress::pause();        // the bar as it is, paused colour
//     dil::taskbar_progress::set(55);        // back to normal, at 55
//     dil::taskbar_progress::error();        // the bar as it is, error colour
//     dil::taskbar_progress::end();          // gone
//
// From a .dil: Dil.taskbarProgress.start(), .set(40), .pause(), .error(),
// .end(), each with an optional Window last, and .available() -- dilc's
// builtins, compiled into these calls (a Window left out is null).
//
// States: start() is indeterminate until the first set(). set() shows the
// value (clamped to 0..100) in the normal colour, starting the bar if it was
// not up, and ends a pause or an error. pause() and error() keep the value and
// change only the colour; called while indeterminate they show a full bar, so
// the state is seen. end() takes the bar away.
//
// `window`: a Window value (the root of a Window element, as dil_windows.h
// names one), null for the app's own window. Only Windows has a button per
// window -- the app's own, and each independent Window -- so only there does it
// pick one (an owned Window has no button: nothing shows); macOS and Linux have
// one icon for the app, and every call shows on it, whichever window it names. Each window keeps its own state on Windows; a
// window not shown yet gets it when its button appears.
//
//   Windows  ITaskbarList3 on the window's button: SetProgressState (normal,
//            indeterminate, paused, error) and SetProgressValue; put back when
//            the button is made again (Explorer restarted, the window hidden
//            and shown).
//   Linux    com.canonical.Unity.LauncherEntry over the session bus (KDE
//            Plasma, Ubuntu Dock / Dash to Dock, Dash to Panel, Plank, Latte):
//            progress, progress-visible, and urgent for error(). Indeterminate
//            shows an empty bar; paused shows the bar as it is. Matched to the
//            app by its .desktop file: the app id, or the Linux manifest's
//            "desktop_id". Stock GNOME Shell shows none of it.
//   macOS    the Dock tile, drawn by DIL: the app's icon with a bar across its
//            foot, the accent colour, red for error, yellow for paused, and a
//            sliding segment while indeterminate. Written without a Mac to try
//            it on.
//   Android, iOS: available() is false and every call does nothing.
//
// Frame thread (the UI thread), as every window call is.
//
// Opt-in: dil_app(... TASKBAR_PROGRESS).
#pragma once

namespace dil {

class Item;

namespace taskbar_progress {

// Whether this platform shows a progress bar on a taskbar button or dock icon
// at all (false on Android and iOS). True on Linux even where the desktop
// shows nothing: no one can ask the shell whether it listens.
bool available();

// Busy: an indeterminate bar until the first set().
void start(const Item* window = nullptr);

// The value, 0..100 (clamped), in the normal colour. Starts the bar if it is
// not up, and ends a pause or an error.
void set(double percent, const Item* window = nullptr);

// The bar as it is, in the paused colour (Windows' yellow), or the error
// colour (red; Linux's urgent). A full bar while indeterminate.
void pause(const Item* window = nullptr);
void error(const Item* window = nullptr);

// No bar.
void end(const Item* window = nullptr);

} // namespace taskbar_progress
} // namespace dil
