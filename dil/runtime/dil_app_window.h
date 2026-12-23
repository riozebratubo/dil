// DIL - the app's own window, as something to show, hide and quit from C++:
// what a tray icon needs (dil/tray/dil_tray.h) -- "Show" brings the window
// back, closing it only hides it while the icon is up, "Exit" really quits.
//
// A desktop host installs its hooks once (dil_app_win32.cpp, dil_app_linux.cpp);
// with none -- Android, iOS, the preview, a host not written yet -- every call
// answers false and changes nothing. Frame thread.
#pragma once

namespace dil {
namespace app_window {

struct Hooks
{
    void (*show)() = nullptr;    // shown, restored if minimised, and brought to the front
    void (*hide)() = nullptr;    // off the screen and the taskbar, the app still running
    bool (*shown)() = nullptr;
    void (*quit)() = nullptr;    // closes the app for real, whatever close_hides() says
};

// The host's, once.
void install(const Hooks& h);
bool available();

bool show();
bool hide();
bool shown();
// Ends the app: the host's own quit, past close_hides().
bool quit();

// While on, the user closing the app's window (its close button, Alt+F4)
// hides it instead of ending the app. The host asks close_hides() when the
// window is closed; Application::quit() and quit() above are not a user's
// close and end the app regardless.
void set_close_hides(bool on);
bool close_hides();

// Asked by close_hides() as the window closes, when set: false and the close
// really closes. dil::tray sets it to "an icon is in the tray", so a window is
// never hidden with nothing left to bring it back (the icon switched off, or a
// desktop with no tray; review 2026-11-20c).
void set_close_hides_guard(bool (*ok)());

// Asked by the host as the user closes the window, before close_hides(): false
// and the window stays as it is -- the ApplicationWindow's onClosing refused
// (dil_window.h's app_close_query_set(), which dilc gives it to). True with no
// onClosing. Application::quit() and quit() above are not a user's close, and
// ask nothing.
bool close_allowed();

// What the user's close does, asked by the app itself (ApplicationWindow's
// close()): onClosing first, then hidden where close_hides() says so, else the
// app ends. False when onClosing refused, or the host has no window to close.
bool close();

// Asked before Application::run() (dil_main()): the window is not shown when the
// app starts -- a server that starts in the tray, at login. show() brings it
// up later. A host that cannot keep a window hidden shows it anyway.
void set_start_hidden(bool on);
bool start_hidden();

} // namespace app_window
} // namespace dil
