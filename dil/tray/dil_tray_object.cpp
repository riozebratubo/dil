// `SystemTrayIcon { }`'s native object: see dil_tray_object.h.

#include "dil/tray/dil_tray_object.h"

#include "dil/runtime/dil_app_window.h"

namespace dil {

namespace {

TrayIconClient* g_owner = nullptr;   // the client the icon's events go to

} // namespace

TrayIconClient::~TrayIconClient()
{
    if (g_owner == this)
    {
        g_owner = nullptr;
        tray::set_events(tray::Events());
        tray::hide();
        app_window::set_close_hides(false);
    }
}

void TrayIconClient::own()
{
    if (g_owner == this)
        return;
    g_owner = this;
    tray::Events ev;
    ev.activated       = [this](tray::Reason r) { activated((int)r); };
    ev.triggered       = [this](const std::string& id) { triggered(id); };
    ev.message_clicked = [this]() { messageClicked(); };
    tray::set_events(ev);
}

bool TrayIconClient::getWindowShown() const { return app_window::shown(); }

void TrayIconClient::setVisible(bool on)
{
    visible_ = on;
    if (on)
    {
        own();
        tray::show();
    }
    else if (g_owner == this)
        tray::hide();
}

bool TrayIconClient::setIcon(const std::string& source)
{
    if (tray::set_icon_file(source))
        return true;
    tray::set_icon_rgba({}, 0, 0);
    return false;
}

void TrayIconClient::setMenu(const std::vector<std::string>& ids, const std::vector<std::string>& texts,
                             const std::vector<int>& flags, const std::vector<std::string>& parents)
{
    std::vector<tray::MenuItem> items;
    for (size_t i = 0; i < ids.size(); ++i)
    {
        tray::MenuItem it;
        it.id        = ids[i];
        it.text      = i < texts.size() ? texts[i] : std::string();
        const int f  = i < flags.size() ? flags[i] : 1;
        it.enabled   = (f & 1) != 0;
        it.checkable = (f & 2) != 0;
        it.checked   = (f & 4) != 0;
        it.separator = (f & 8) != 0;
        it.parent    = i < parents.size() ? parents[i] : std::string();
        items.push_back(it);
    }
    tray::set_menu(items);
}

void TrayIconClient::showWindow() { app_window::show(); }

void TrayIconClient::hideWindow() { app_window::hide(); }

void TrayIconClient::toggleWindow()
{
    if (app_window::shown())
        app_window::hide();
    else
        app_window::show();
}

void TrayIconClient::setCloseHidesWindow(bool on) { app_window::set_close_hides(on); }

void TrayIconClient::quit() { app_window::quit(); }

} // namespace dil
