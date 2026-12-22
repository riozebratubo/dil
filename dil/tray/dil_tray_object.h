// `SystemTrayIcon { }` -- the declarative face of dil::tray.
//
// dil/controls/tray/system_tray_icon.dil declares `TrayIconClient` as a
// native object over this class, and the SystemTrayIcon element over that: the
// element keeps the menu as a list<TrayMenuItem> and hands it over flattened,
// since a native object's functions take lists of plain values. Every signal
// is raised on the frame thread.
//
// One icon per process: the newest client to be shown owns it, and a client
// that goes takes the icon with it only if it owned it.
//
// Opt-in: dil_app(... SYSTEM_TRAY).
#pragma once

#include "dil/tray/dil_tray.h"

#include <functional>
#include <string>
#include <vector>

namespace dil {

// A signal in the shape dilc's native objects expect.
template <typename... A>
struct TraySignal
{
    std::vector<std::function<void(A...)>> slots;

    int connect(std::function<void(A...)> f)
    {
        slots.push_back(std::move(f));
        return (int)slots.size();
    }
    void operator()(A... a) const
    {
        for (const auto& f : slots)
            f(a...);
    }
};

class TrayIconClient
{
public:
    TrayIconClient() = default;
    ~TrayIconClient();
    TrayIconClient(const TrayIconClient&)            = delete;
    TrayIconClient& operator=(const TrayIconClient&) = delete;

    //-- what it reports -------------------------------------------------------------

    bool getAvailable() const { return tray::available(); }
    bool getWindowShown() const;

    //-- what the element calls ---------------------------------------------------------

    void setVisible(bool on);
    // "" is the app's own icon; else a PNG or JPEG file (a path or file:// URL).
    // False when it cannot be read (the app's icon is shown then).
    bool setIcon(const std::string& source);
    void setToolTip(const std::string& text) { tray::set_tooltip(text); }
    void setTitle(const std::string& text) { tray::set_title(text); }
    // The menu, flattened: one entry of each list per item. flags: 1 enabled,
    // 2 checkable, 4 checked, 8 separator.
    void setMenu(const std::vector<std::string>& ids, const std::vector<std::string>& texts,
                 const std::vector<int>& flags, const std::vector<std::string>& parents);
    bool showMessage(const std::string& title, const std::string& text, int kind)
    {
        return tray::show_message(title, text, kind);
    }

    // The app's own window (dil_app_window.h).
    void showWindow();
    void hideWindow();
    void toggleWindow();
    void setCloseHidesWindow(bool on);
    void quit();

    //-- signals -------------------------------------------------------------------

    TraySignal<int>         activated;        // tray::Reason
    TraySignal<std::string> triggered;        // a menu item's id
    TraySignal<>            messageClicked;

private:
    void own();

    bool visible_ = false;
};

} // namespace dil
