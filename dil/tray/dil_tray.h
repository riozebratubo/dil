// dil::tray -- an icon in the desktop's system tray (the notification area on
// Windows, a StatusNotifierItem on Linux, the menu bar's status items on macOS),
// with a tooltip, a menu, clicks and balloon messages; and the app's own window
// shown, hidden and closed-to-tray from it (dil/runtime/dil_app_window.h).
//
//     dil::tray::Events ev;
//     ev.activated = [](dil::tray::Reason r) { if (r == dil::tray::Reason::Trigger) dil::app_window::show(); };
//     ev.triggered = [](const std::string& id) { if (id == "quit") dil::app_window::quit(); };
//     dil::tray::set_events(ev);
//     dil::tray::set_tooltip("an app: 2 phones");
//     dil::tray::set_menu({ { "show", "Show" }, { "", "", true, false, false, true }, { "quit", "Exit" } });
//     dil::tray::show();                         // the app's own icon unless set_icon_*()
//     dil::app_window::set_close_hides(true);    // the window's close button now hides it
//
// A .dil writes `SystemTrayIcon { }` (dil/controls/tray/system_tray_icon.dil),
// A SystemTrayIcon near enough, over the native object in
// dil_tray_object.h.
//
// One icon per process. Everything runs on the frame thread, and so do the
// events: Windows delivers them to a hidden window of the frame thread; Linux
// through the session bus the host already dispatches (dil::dbus, DIL's own
// client: no libappindicator, no GTK); macOS through the Cocoa run loop.
//
//   Windows  Shell_NotifyIcon (version 4), re-added when Explorer restarts; the
//            menu is a native popup menu; messages are balloons (toasts on 10+).
//   Linux    org.kde.StatusNotifierItem + com.canonical.dbusmenu, registered with
//            org.kde.StatusNotifierWatcher (KDE, XFCE, Cinnamon, MATE, LXQt, Budgie;
//            GNOME with the AppIndicator extension); registered again when the
//            watcher comes back. Messages go through org.freedesktop.Notifications.
//            Without a watcher, available() is false and show() changes nothing.
//   macOS    NSStatusItem with an NSMenu (written without a Mac to try it on).
//   Android, iOS: available() is false; everything else is a no-op.
//
// Opt-in: dil_app(... SYSTEM_TRAY).
#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace dil {
namespace tray {

// Why the icon was activated: numbered.
enum class Reason : int
{
    Unknown     = 0,
    Context     = 1,   // the menu was asked for (it is shown by the tray itself)
    DoubleClick = 2,
    Trigger     = 3,   // a click
    MiddleClick = 4,
};

struct MenuItem
{
    std::string id;               // what `triggered` hands back
    std::string text;
    bool        enabled   = true;
    bool        checkable = false;
    bool        checked   = false;
    bool        separator = false; // a line; id and text ignored
    std::string parent;           // the id of the item this one is in (a submenu); "" = the top level
};

struct Events
{
    std::function<void(Reason)>             activated;
    std::function<void(const std::string&)> triggered;        // a menu item, by id
    std::function<void()>                   message_clicked;  // the balloon of show_message()
};

// Whether this desktop shows tray icons at all (Linux: a StatusNotifierWatcher
// is on the session bus). May change while running on Linux.
bool available();

bool show();          // false when unavailable; the icon comes when it can
void hide();
bool shown();         // asked to be shown (not whether a tray is there to show it)

// The picture: straight RGBA, any size (scaled by the tray); empty is the
// app's own icon (Windows: the exe's icon resource; Linux: the icon named by
// the app id, with the PNG beside the binary as pixels; macOS: the app's).
void set_icon_rgba(const std::vector<uint8_t>& rgba, int w, int h);
// ...or a PNG or JPEG file; "" is the app's own. False when it cannot be read.
bool set_icon_file(const std::string& path);

void set_tooltip(const std::string& text);
void set_title(const std::string& text);     // Linux's Title, the tooltip's heading elsewhere
// The whole menu, replaced. A checkable item is not flipped by the tray: the
// app hears `triggered` and sends the menu again with the new state.
void set_menu(const std::vector<MenuItem>& items);

// A message from the icon: 0 information, 1 warning, 2 critical, 3 no icon
// (no icon; Windows has no shield or bulb then). False when the
// icon is not up or the platform has no way.
bool show_message(const std::string& title, const std::string& text, int kind = 0);

void set_events(Events ev);

//-----------------------------------------------------------------------------
// For the backends (dil_tray_<os>.cpp), not for apps.
//-----------------------------------------------------------------------------

namespace detail {

struct State
{
    bool                  visible = false;
    std::vector<uint8_t>  rgba;           // empty: the app's own
    int                   w = 0, h = 0;
    std::string           tooltip;
    std::string           title;
    std::vector<MenuItem> menu;
    uint32_t              revision = 0;   // moves on every change
};

const State& state();
// Called by a backend when something happened.
void activated(Reason r);
void triggered(const std::string& id);
void message_clicked();

// Each backend's.
bool backend_available();
void backend_update(const State& s);   // show, change or hide (s.visible)
bool backend_message(const std::string& title, const std::string& text, int kind);

} // namespace detail

} // namespace tray
} // namespace dil
