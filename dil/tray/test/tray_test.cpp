// dil::tray on Windows (dil_tray_win32.cpp), driven through its hidden window
// the way the shell drives it: the callback message with NOTIFYICON_VERSION_4's
// events, "TaskbarCreated", and keys posted to the menu's own modal loop. The
// icon really goes into the notification area for a moment (where there is an
// Explorer to take it); no mouse moves and no balloon pops up.

#include "dil/runtime/dil_app_window.h"
#include "dil/tray/dil_tray.h"

#include "dil/test/dil_test.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <shellapi.h>

#include <memory>
#include <string>
#include <vector>

namespace {

// dil_tray_win32.cpp's: the callback message, the icon's id, the window class.
const UINT     kCallback = WM_APP + 0x7e1;
const UINT     kIconId   = 1;
const wchar_t* kClass    = L"DilTrayWindow";

std::vector<dil::tray::Reason> g_activated;
std::vector<std::string>       g_triggered;
int                            g_balloon_clicks = 0;

void listen()
{
    g_activated.clear();
    g_triggered.clear();
    g_balloon_clicks = 0;
    dil::tray::Events ev;
    ev.activated       = [](dil::tray::Reason r) { g_activated.push_back(r); };
    ev.triggered       = [](const std::string& id) { g_triggered.push_back(id); };
    ev.message_clicked = [] { ++g_balloon_clicks; };
    dil::tray::set_events(ev);
}

// The tray's window: this thread's, by class (another process -- a running
// an app -- may have one of the same class).
HWND tray_window()
{
    HWND found = nullptr;
    EnumThreadWindows(
        GetCurrentThreadId(),
        [](HWND h, LPARAM lp) -> BOOL {
            wchar_t name[64] = {};
            GetClassNameW(h, name, 64);
            if (wcscmp(name, kClass) != 0)
                return TRUE;
            *(HWND*)lp = h;
            return FALSE;
        },
        (LPARAM)&found);
    return found;
}

// Whether the shell holds an icon of this window's: modifying one it does not
// have fails.
bool in_tray(HWND hwnd)
{
    NOTIFYICONDATAW nd{};
    nd.cbSize = sizeof nd;
    nd.hWnd   = hwnd;
    nd.uID    = kIconId;
    nd.uFlags = NIF_TIP;
    wcscpy_s(nd.szTip, L"probe");
    return Shell_NotifyIconW(NIM_MODIFY, &nd) != 0;
}

bool have_shell() { return FindWindowW(L"Shell_TrayWnd", nullptr) != nullptr; }

void event(HWND hwnd, UINT what) { SendMessageW(hwnd, kCallback, MAKEWPARAM(100, 100), MAKELPARAM(what, kIconId)); }

void pump()
{
    MSG m;
    while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE))
    {
        TranslateMessage(&m);
        DispatchMessageW(&m);
    }
}

} // namespace

DIL_TEST(Tray, icon_goes_into_the_tray_and_away)
{
    DIL_VERIFY(dil::tray::available());
    dil::tray::set_tooltip("dil tray test");
    DIL_VERIFY(dil::tray::show());
    DIL_VERIFY(dil::tray::shown());
    const HWND hwnd = tray_window();
    DIL_VERIFY(hwnd != nullptr);
    if (!have_shell())
        DIL_SKIP("no Explorer in this session to hold the icon");
    DIL_VERIFY(in_tray(hwnd));
    dil::tray::hide();
    DIL_VERIFY(!dil::tray::shown());
    DIL_VERIFY(!in_tray(hwnd));
}

DIL_TEST(Tray, clicks_arrive_as_their_reasons)
{
    listen();
    dil::tray::show();
    const HWND hwnd = tray_window();
    DIL_VERIFY(hwnd != nullptr);

    // Version 4 sends NIN_SELECT and some shells WM_LBUTTONUP as well: one
    // click, one Trigger.
    event(hwnd, NIN_SELECT);
    event(hwnd, WM_LBUTTONUP);
    DIL_COMPARE(g_activated.size(), (size_t)1);
    DIL_COMPARE((int)g_activated[0], (int)dil::tray::Reason::Trigger);
    Sleep(350);
    event(hwnd, NIN_KEYSELECT);   // a later one (the keyboard's) counts again
    DIL_COMPARE(g_activated.size(), (size_t)2);

    event(hwnd, WM_LBUTTONDBLCLK);
    event(hwnd, WM_MBUTTONUP);
    DIL_COMPARE(g_activated.size(), (size_t)4);
    DIL_COMPARE((int)g_activated[2], (int)dil::tray::Reason::DoubleClick);
    DIL_COMPARE((int)g_activated[3], (int)dil::tray::Reason::MiddleClick);

    event(hwnd, NIN_BALLOONUSERCLICK);
    DIL_COMPARE(g_balloon_clicks, 1);
    dil::tray::hide();
}

DIL_TEST(Tray, the_menu_hands_back_the_chosen_items_id)
{
    listen();
    // A separator and a submenu between: commands are the items' places, not
    // their visible order.
    std::vector<dil::tray::MenuItem> menu(5);
    menu[0].id = "show";
    menu[0].text = "Show";
    menu[1].separator = true;
    menu[2].id = "auto";
    menu[2].text = "Start at login";
    menu[2].checkable = menu[2].checked = true;
    menu[3].id = "more";
    menu[3].text = "More";
    menu[4].id = "quit";
    menu[4].text = "Exit";
    std::vector<dil::tray::MenuItem> with_sub = menu;
    dil::tray::MenuItem about;
    about.id     = "about";
    about.text   = "About";
    about.parent = "more";
    with_sub.insert(with_sub.begin() + 4, about);   // inside "More": not on the top level
    dil::tray::set_menu(with_sub);
    DIL_COMPARE(dil::tray::detail::state().menu.size(), (size_t)6);
    dil::tray::show();
    const HWND hwnd = tray_window();
    DIL_VERIFY(hwnd != nullptr);

    // The menu runs a modal loop on this thread: keys posted to its owner
    // reach it. Down x4 walks Show, Start at login, More, Exit.
    static HWND s_owner = nullptr;
    s_owner             = hwnd;
    const UINT_PTR t    = SetTimer(nullptr, 0, 150, [](HWND, UINT, UINT_PTR id, DWORD) {
        KillTimer(nullptr, id);
        for (int i = 0; i < 4; ++i)
            PostMessageW(s_owner, WM_KEYDOWN, VK_DOWN, 0);
        PostMessageW(s_owner, WM_KEYDOWN, VK_RETURN, 0);
    });
    DIL_VERIFY(t != 0);
    event(hwnd, WM_CONTEXTMENU);   // returns once the menu closed
    pump();
    DIL_COMPARE(g_activated.size(), (size_t)1);
    DIL_COMPARE((int)g_activated[0], (int)dil::tray::Reason::Context);
    DIL_COMPARE(g_triggered.size(), (size_t)1);
    DIL_COMPARE(g_triggered[0], std::string("quit"));

    // Escape closes it with nothing chosen.
    SetTimer(nullptr, 0, 150, [](HWND, UINT, UINT_PTR id, DWORD) {
        KillTimer(nullptr, id);
        PostMessageW(s_owner, WM_KEYDOWN, VK_ESCAPE, 0);
    });
    event(hwnd, WM_CONTEXTMENU);
    pump();
    DIL_COMPARE(g_triggered.size(), (size_t)1);
    dil::tray::hide();
}

// Two items that share an id and are their own parent: each was a submenu of
// both, at every level down to the depth limit -- 2^16 menus, past the 10 000
// USER objects Windows gives a process, so the menu took seconds to build and
// came up broken. An item opens no submenu its id is already above it in.
DIL_TEST(Tray, a_menu_whose_items_are_their_own_parent_still_opens)
{
    listen();
    std::vector<dil::tray::MenuItem> menu(4);
    menu[0].id     = "loop";
    menu[0].text   = "Loop";
    menu[1].id     = "loop";
    menu[1].text   = "Again";
    menu[1].parent = "loop";
    menu[2].id     = "loop";
    menu[2].text   = "And again";
    menu[2].parent = "loop";
    menu[3].id     = "quit";
    menu[3].text   = "Exit";
    dil::tray::set_menu(menu);
    dil::tray::show();
    const HWND hwnd = tray_window();
    DIL_VERIFY(hwnd != nullptr);

    // Down x2 walks Loop, Exit: the top level is whole.
    static HWND s_owner = nullptr;
    s_owner             = hwnd;
    SetTimer(nullptr, 0, 150, [](HWND, UINT, UINT_PTR id, DWORD) {
        KillTimer(nullptr, id);
        PostMessageW(s_owner, WM_KEYDOWN, VK_DOWN, 0);
        PostMessageW(s_owner, WM_KEYDOWN, VK_DOWN, 0);
        PostMessageW(s_owner, WM_KEYDOWN, VK_RETURN, 0);
    });
    const ULONGLONG t0 = GetTickCount64();
    event(hwnd, WM_CONTEXTMENU);   // returns once the menu closed
    const ULONGLONG took = GetTickCount64() - t0;
    pump();
    DIL_VERIFY(took < 2000);
    DIL_COMPARE(g_triggered.size(), (size_t)1);
    DIL_COMPARE(g_triggered[0], std::string("quit"));
    dil::tray::hide();
}

DIL_TEST(Tray, explorer_restarting_gets_the_icon_back)
{
    if (!have_shell())
        DIL_SKIP("no Explorer in this session to hold the icon");
    dil::tray::show();
    const HWND hwnd = tray_window();
    DIL_VERIFY(in_tray(hwnd));
    // What an Explorer restart leaves: the shell no longer has it...
    NOTIFYICONDATAW nd{};
    nd.cbSize = sizeof nd;
    nd.hWnd   = hwnd;
    nd.uID    = kIconId;
    Shell_NotifyIconW(NIM_DELETE, &nd);
    DIL_VERIFY(!in_tray(hwnd));
    // ...and the new one says so to every top-level window.
    SendMessageW(hwnd, RegisterWindowMessageW(L"TaskbarCreated"), 0, 0);
    DIL_VERIFY(in_tray(hwnd));
    dil::tray::hide();
    DIL_VERIFY(!in_tray(hwnd));
}

// A handler may drop the events it was called through -- a tray icon's
// SystemTrayIcon destroyed by its own activation, whose destructor sets
// empty events -- and still finish: it runs from a copy (review 2026-11-04d).
DIL_TEST(Tray, a_handler_may_drop_the_events_it_runs_from)
{
    static std::weak_ptr<int> s_watch;
    static bool               s_alive_inside = false;
    s_alive_inside = false;
    auto token     = std::make_shared<int>(7);
    s_watch        = token;
    {
        dil::tray::Events ev;
        ev.activated = [token](dil::tray::Reason) {
            dil::tray::set_events(dil::tray::Events());   // what ~TrayIconClient does
            s_alive_inside = !s_watch.expired() && *token == 7;
        };
        dil::tray::set_events(ev);
    }
    token.reset();   // the handler's capture is the only owner now
    dil::tray::detail::activated(dil::tray::Reason::Trigger);
    DIL_VERIFY(s_alive_inside);
    DIL_VERIFY(s_watch.expired());   // and it goes once the call is over
}

// closeHidesWindow only while an icon is up to bring the window back (review
// 2026-11-20c): with the icon hidden, the close button really closes.
DIL_TEST(Tray, closing_hides_the_window_only_while_the_icon_is_up)
{
    dil::app_window::Hooks h;
    h.show = [] {};
    h.hide = [] {};
    dil::app_window::install(h);
    dil::app_window::set_close_hides(true);
    dil::tray::hide();
    DIL_VERIFY(!dil::app_window::close_hides());   // no icon: a close closes
    dil::tray::show();
    DIL_VERIFY(dil::app_window::close_hides());    // the icon is there: a close hides
    dil::tray::hide();
    DIL_VERIFY(!dil::app_window::close_hides());
    dil::app_window::set_close_hides(false);
    dil::tray::show();
    DIL_VERIFY(!dil::app_window::close_hides());   // not asked for at all
    dil::tray::hide();
    dil::app_window::install(dil::app_window::Hooks());
}
