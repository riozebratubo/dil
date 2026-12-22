// dil::tray on Windows: Shell_NotifyIcon. See dil_tray.h.
//
// The icon's messages go to a hidden window of the frame thread's own (the
// host's loop dispatches every window of its thread), which is also the owner
// a popup menu needs: TrackPopupMenu closes properly only when its owner is
// the foreground window, so the window is made foreground just before. When
// Explorer restarts it broadcasts "TaskbarCreated" and the icon is added again.

#include "dil/tray/dil_tray.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <shellapi.h>

#include <algorithm>
#include <cstring>
#include <map>
#include <string>
#include <vector>

#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")

namespace dil {
namespace tray {
namespace detail {

namespace {

#ifndef WM_DPICHANGED
#define WM_DPICHANGED 0x02E0
#endif

// Everything here runs on the frame thread (the window's), so the
// function-local statics below need no thread-safe initialisation.
const UINT     kCallback = WM_APP + 0x7e1;
const UINT     kIconId   = 1;
const wchar_t* kClass    = L"DilTrayWindow";

HWND  g_hwnd    = nullptr;
UINT  g_created = 0;          // "TaskbarCreated"
bool  g_added   = false;
DWORD g_last_trigger = 0;     // GetTickCount() of the last click handed on
HICON g_icon    = nullptr;
bool  g_own_icon = false;     // made from the app's rgba (g_icon_rgba)
bool  g_destroy  = false;     // g_icon is ours to destroy: the rgba one, or the exe's loaded unshared
std::vector<uint8_t> g_icon_rgba;

// The icon let go, so the next current_icon() makes one again.
void drop_icon()
{
    if (g_destroy && g_icon)
        DestroyIcon(g_icon);
    g_icon     = nullptr;
    g_own_icon = false;
    g_destroy  = false;
    g_icon_rgba.clear();
}

std::wstring wide(const std::string& s)
{
    if (s.empty())
        return std::wstring();
    const int    n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
    std::wstring w((size_t)n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), &w[0], n);
    return w;
}

void copy_into(wchar_t* dst, size_t cap, const std::string& s)
{
    std::wstring w = wide(s);
    if (w.size() >= cap)
    {
        w.resize(cap - 1);
        // Not half a character: a high surrogate left last loses its pair.
        if (!w.empty() && w.back() >= 0xD800 && w.back() <= 0xDBFF)
            w.pop_back();
    }
    std::memcpy(dst, w.c_str(), (w.size() + 1) * sizeof(wchar_t));
}

// The small-icon size at the taskbar's DPI now (the primary monitor's).
// GetSystemMetrics answers for the DPI the process started at, so after a
// scale change it would keep the old size. Both calls are looked up: Windows
// 8.1 and 10 1607 brought them.
int small_icon_px()
{
    using DpiForMonitor = HRESULT(WINAPI*)(HMONITOR, int, UINT*, UINT*);
    using MetricsForDpi = int(WINAPI*)(int, UINT);
    static DpiForMonitor dpi_for = [] {
        HMODULE m = LoadLibraryExW(L"shcore.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        return m ? (DpiForMonitor)(void*)GetProcAddress(m, "GetDpiForMonitor") : (DpiForMonitor) nullptr;
    }();
    static MetricsForDpi metrics_for =
        (MetricsForDpi)(void*)GetProcAddress(GetModuleHandleW(L"user32.dll"), "GetSystemMetricsForDpi");
    if (dpi_for && metrics_for)
    {
        UINT dx = 0, dy = 0;
        if (SUCCEEDED(dpi_for(MonitorFromPoint(POINT{ 0, 0 }, MONITOR_DEFAULTTOPRIMARY), 0 /* effective */, &dx, &dy)) &&
            dx > 0)
            if (const int n = metrics_for(SM_CXSMICON, dx); n > 0)
                return n;
    }
    return GetSystemMetrics(SM_CXSMICON);
}

// An HICON from straight RGBA, at the size the tray draws (small icon metrics).
HICON icon_from_rgba(const std::vector<uint8_t>& rgba, int w, int h)
{
    const int size = small_icon_px() * 2;   // a little over: Windows shrinks it cleanly
    const int cs   = size > 0 ? size : 32;
    BITMAPV5HEADER bi{};
    bi.bV5Size        = sizeof bi;
    bi.bV5Width       = cs;
    bi.bV5Height      = -cs;   // top-down
    bi.bV5Planes      = 1;
    bi.bV5BitCount    = 32;
    bi.bV5Compression = BI_BITFIELDS;
    bi.bV5RedMask     = 0x00FF0000;
    bi.bV5GreenMask   = 0x0000FF00;
    bi.bV5BlueMask    = 0x000000FF;
    bi.bV5AlphaMask   = 0xFF000000;
    void*   bits = nullptr;
    HDC     dc   = GetDC(nullptr);
    HBITMAP color = CreateDIBSection(dc, (BITMAPINFO*)&bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    ReleaseDC(nullptr, dc);
    if (!color || !bits)
        return nullptr;
    // Into the square, the aspect kept. Shrinking averages every source pixel
    // under an icon pixel (a 256 px icon nearest-sampled to 32 came out
    // jagged), weighted by alpha so transparent pixels lend no colour to the
    // edges; growing takes the nearest (review 2026-11-20b).
    uint32_t*    out = (uint32_t*)bits;
    const double sc  = (double)cs / (w > h ? w : h);
    const int    ow = (int)(w * sc), oh = (int)(h * sc);
    const int    ox = (cs - ow) / 2, oy = (cs - oh) / 2;
    auto span = [](int i, double scale, int limit, int& from, int& to) {
        from = (int)(i / scale);
        to   = (int)((i + 1) / scale);
        if (from >= limit)
            from = limit - 1;
        if (to <= from)
            to = from + 1;
        if (to > limit)
            to = limit;
    };
    for (int y = 0; y < cs; ++y)
        for (int x = 0; x < cs; ++x)
        {
            uint32_t px = 0;
            if (x >= ox && x < ox + ow && y >= oy && y < oy + oh)
            {
                int x0, x1, y0, y1;
                span(x - ox, sc, w, x0, x1);
                span(y - oy, sc, h, y0, y1);
                uint64_t r = 0, g = 0, b = 0, a = 0, n = 0;
                for (int sy = y0; sy < y1; ++sy)
                    for (int sx = x0; sx < x1; ++sx, ++n)
                    {
                        const uint8_t* p = &rgba[((size_t)sy * w + sx) * 4];
                        r += (uint64_t)p[0] * p[3];
                        g += (uint64_t)p[1] * p[3];
                        b += (uint64_t)p[2] * p[3];
                        a += p[3];
                    }
                if (a > 0)
                {
                    const uint32_t ra = (uint32_t)((a + n / 2) / n);
                    px = (ra << 24) | ((uint32_t)((r + a / 2) / a) << 16) | ((uint32_t)((g + a / 2) / a) << 8) |
                         (uint32_t)((b + a / 2) / a);
                }
            }
            out[(size_t)y * cs + x] = px;
        }
    // Zeroed: CreateBitmap without bits leaves them undefined, and the mask is
    // read where alpha is not (high contrast, DrawIconEx with DI_MASK).
    const std::vector<uint8_t> zeros((size_t)((cs + 15) / 16 * 2) * (size_t)cs, 0);
    HBITMAP  mask = CreateBitmap(cs, cs, 1, 1, zeros.data());
    ICONINFO ii{};
    ii.fIcon    = TRUE;
    ii.hbmMask  = mask;
    ii.hbmColor = color;
    HICON icon  = CreateIconIndirect(&ii);
    DeleteObject(mask);
    DeleteObject(color);
    return icon;
}

HICON current_icon(const State& s)
{
    const bool want_own = !s.rgba.empty();
    if (want_own && g_own_icon && g_icon && g_icon_rgba == s.rgba)
        return g_icon;
    if (!want_own && !g_own_icon && g_icon)
        return g_icon;
    drop_icon();
    if (want_own)
    {
        g_icon = icon_from_rgba(s.rgba, s.w, s.h);
        if (g_icon)
        {
            g_own_icon  = true;
            g_destroy   = true;
            g_icon_rgba = s.rgba;
        }
    }
    if (!g_icon)
    {
        // The exe's own icon (the app's manifest icon, resource 1), at the
        // tray's size now. Not LR_SHARED: a shared load returns the first one
        // cached "regardless of the size requested", so after a DPI change the
        // old size came back (review 2026-11-20c). Loaded unshared, it is ours.
        const int px = small_icon_px();
        g_icon = (HICON)LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1), IMAGE_ICON, px, px, 0);
        g_destroy = g_icon != nullptr;
        if (!g_icon)
            g_icon = LoadIconW(nullptr, MAKEINTRESOURCEW(32512));   // IDI_APPLICATION, shared
    }
    return g_icon;
}

void fill(NOTIFYICONDATAW& nd, const State& s)
{
    nd.cbSize           = sizeof nd;
    nd.hWnd             = g_hwnd;
    nd.uID              = kIconId;
    nd.uFlags           = NIF_MESSAGE | NIF_ICON | NIF_TIP | NIF_SHOWTIP;
    nd.uCallbackMessage = kCallback;
    nd.hIcon            = current_icon(s);
    std::string tip     = s.tooltip;
    if (!s.title.empty())
        tip = tip.empty() ? s.title : s.title + "\n" + tip;
    copy_into(nd.szTip, sizeof nd.szTip / sizeof nd.szTip[0], tip);
}

void add(const State& s)
{
    NOTIFYICONDATAW nd{};
    fill(nd, s);
    if (Shell_NotifyIconW(NIM_ADD, &nd))
    {
        g_added         = true;
        nd.uVersion     = NOTIFYICON_VERSION_4;
        Shell_NotifyIconW(NIM_SETVERSION, &nd);
    }
}

void remove_icon()
{
    if (!g_added)
        return;
    NOTIFYICONDATAW nd{};
    nd.cbSize = sizeof nd;
    nd.hWnd   = g_hwnd;
    nd.uID    = kIconId;
    Shell_NotifyIconW(NIM_DELETE, &nd);
    g_added = false;
}

// The menu, built from the state each time it is shown; commands are the
// items' index + 1. Nested only so deep, and an item whose id is already a
// submenu above it opens none: duplicate ids can make an item its own
// submenu, and two items sharing one such id doubled the menus at every
// level -- 2^16 of them, past what Windows lets a process make.
constexpr int kMaxMenuLevels = 16;

HMENU build_menu(const std::vector<MenuItem>& items, const std::string& parent, int level = 0,
                 std::vector<std::string>* above = nullptr)
{
    std::vector<std::string> root;
    if (!above)
        above = &root;
    HMENU m = CreatePopupMenu();
    for (size_t i = 0; i < items.size(); ++i)
    {
        const MenuItem& it = items[i];
        if (it.parent != parent)
            continue;
        if (it.separator)
        {
            AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
            continue;
        }
        bool has_children = false;
        if (level + 1 < kMaxMenuLevels && !it.id.empty() &&
            std::find(above->begin(), above->end(), it.id) == above->end())
            for (const MenuItem& c : items)
                has_children = has_children || c.parent == it.id;
        UINT flags = MF_STRING | (it.enabled ? 0 : MF_GRAYED) | (it.checkable && it.checked ? MF_CHECKED : 0);
        const std::wstring text = wide(it.text);
        if (has_children)
        {
            above->push_back(it.id);
            HMENU sub = build_menu(items, it.id, level + 1, above);
            above->pop_back();
            AppendMenuW(m, flags | MF_POPUP, (UINT_PTR)sub, text.c_str());
        }
        else
            AppendMenuW(m, flags, (UINT_PTR)(i + 1), text.c_str());
    }
    return m;
}

void show_menu(int x, int y)
{
    const State& s = state();
    if (s.menu.empty())
        return;
    HMENU m = build_menu(s.menu, std::string());
    SetForegroundWindow(g_hwnd);
    const UINT align = GetSystemMetrics(SM_MENUDROPALIGNMENT) ? TPM_RIGHTALIGN : TPM_LEFTALIGN;
    const UINT cmd   = (UINT)TrackPopupMenuEx(m, align | TPM_BOTTOMALIGN | TPM_RIGHTBUTTON | TPM_RETURNCMD |
                                                  TPM_NONOTIFY, x, y, g_hwnd, nullptr);
    PostMessageW(g_hwnd, WM_NULL, 0, 0);
    DestroyMenu(m);
    if (cmd > 0 && cmd <= s.menu.size())
    {
        const std::string id = s.menu[cmd - 1].id;   // copy: the handler may replace the menu
        triggered(id);
    }
}

LRESULT CALLBACK proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg == kCallback)
    {
        // NOTIFYICON_VERSION_4: the event in LOWORD(lp), the anchor in wp.
        const int x = (int)(short)LOWORD(wp), y = (int)(short)HIWORD(wp);
        switch (LOWORD(lp))
        {
        case NIN_SELECT:       // version 4's click
        case NIN_KEYSELECT:
        case WM_LBUTTONUP:     // ...and the plain one some shells send as well: one click, one Trigger
        {
            const DWORD now = GetTickCount();
            if (now - g_last_trigger > 300)
                activated(Reason::Trigger);
            g_last_trigger = now;
            break;
        }
        case WM_LBUTTONDBLCLK:
            activated(Reason::DoubleClick);
            break;
        case WM_MBUTTONUP:
            activated(Reason::MiddleClick);
            break;
        case WM_CONTEXTMENU:
            activated(Reason::Context);
            show_menu(x, y);
            break;
        case NIN_BALLOONUSERCLICK:
            message_clicked();
            break;
        default:
            break;
        }
        return 0;
    }
    if (msg == WM_DPICHANGED || msg == WM_DISPLAYCHANGE || (msg == WM_SETTINGCHANGE && wp == SPI_SETICONMETRICS))
    {
        // The icon was made at the old scale: made again at the new one.
        drop_icon();
        if (g_added)
        {
            NOTIFYICONDATAW nd{};
            fill(nd, state());
            Shell_NotifyIconW(NIM_MODIFY, &nd);
        }
        return DefWindowProcW(hwnd, msg, wp, lp);
    }
    if (g_created && msg == g_created)
    {
        g_added = false;
        if (state().visible)
            add(state());
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

bool ensure_window()
{
    if (g_hwnd)
        return true;
    WNDCLASSEXW wc{};
    wc.cbSize        = sizeof wc;
    wc.lpfnWndProc   = &proc;
    wc.hInstance     = GetModuleHandleW(nullptr);
    wc.lpszClassName = kClass;
    RegisterClassExW(&wc);
    // A real (never shown) top-level window, not a message-only one: it has to
    // be able to become the foreground window for the menu, and to hear the
    // TaskbarCreated broadcast, which message-only windows do not get.
    g_hwnd = CreateWindowExW(WS_EX_TOOLWINDOW, kClass, L"", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr,
                             wc.hInstance, nullptr);
    g_created = RegisterWindowMessageW(L"TaskbarCreated");
    return g_hwnd != nullptr;
}

// The icon goes with the process, not when the user next hovers where it was.
struct Cleanup
{
    ~Cleanup() { remove_icon(); }
} g_cleanup;

} // namespace

bool backend_available() { return true; }

void backend_update(const State& s)
{
    if (!s.visible)
    {
        remove_icon();
        return;
    }
    if (!ensure_window())
        return;
    if (!g_added)
    {
        add(s);
        return;
    }
    NOTIFYICONDATAW nd{};
    fill(nd, s);
    if (!Shell_NotifyIconW(NIM_MODIFY, &nd))
    {
        g_added = false;
        add(s);
    }
}

bool backend_message(const std::string& title, const std::string& text, int kind)
{
    if (!g_added)
        return false;
    NOTIFYICONDATAW nd{};
    nd.cbSize      = sizeof nd;
    nd.hWnd        = g_hwnd;
    nd.uID         = kIconId;
    nd.uFlags      = NIF_INFO;
    nd.dwInfoFlags = kind == 3 ? NIIF_NONE : kind == 2 ? NIIF_ERROR : kind == 1 ? NIIF_WARNING : NIIF_INFO;
    copy_into(nd.szInfoTitle, sizeof nd.szInfoTitle / sizeof nd.szInfoTitle[0], title);
    copy_into(nd.szInfo, sizeof nd.szInfo / sizeof nd.szInfo[0], text.empty() ? std::string(" ") : text);
    return Shell_NotifyIconW(NIM_MODIFY, &nd) != 0;
}

} // namespace detail
} // namespace tray
} // namespace dil
