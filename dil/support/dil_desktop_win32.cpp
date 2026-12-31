#include "dil/support/dil_desktop_win32.h"
#include "dil/runtime/dil_ascii.h"
#include "dil/support/dil_drop_win32.h"

#if defined(_WIN32)

#include <GL/GL.h>
#include <math.h>
#include <stdio.h>
#include <windowsx.h>

#include <algorithm>

#include <imm.h>
#include <dwmapi.h>     // AppBarWindow: a snapped window's visible bounds
// Linked from here: not every project that links dil_support names dwmapi
// (the CMake test suites didn't: DwmGetWindowAttribute went unresolved).
#pragma comment(lib, "dwmapi.lib")
#include <shellapi.h>   // AppBarWindow: SHAppBarMessage

#include "dil/runtime/dil_after.h"     // dil::post: a popup closed from the mouse hook
#include "dil/runtime/dil_keycodes.h"
#include "dil/runtime/dil_screen.h"
#include "dil/runtime/dil_windows.h"
#include "dil/runtime/dil_text_edit.h"
#include "dil/runtime/dil_case.h"
#include "dil/support/dil_desktop.h"
#include "dil/support/dil_key_probe.h"
#include "dil/support/dil_win32_uia.h"

#ifdef _MSC_VER
#pragma comment(lib, "imm32.lib")
#pragma comment(lib, "advapi32.lib")   // the monitors' EDID, from the registry
#endif

namespace dil {
namespace desktop {
namespace win32 {

//-----------------------------------------------------------------------------
// Strings
//-----------------------------------------------------------------------------

std::wstring widen(const std::string& s)
{
    if (s.empty())
        return std::wstring();
    const int n = ::MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring out((size_t)(n > 0 ? n : 0), L'\0');
    if (n > 0)
        ::MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), &out[0], n);
    return out;
}

std::string narrow(const wchar_t* w, int len)
{
    if (!w)
        return std::string();
    const int n = ::WideCharToMultiByte(CP_UTF8, 0, w, len, nullptr, 0, nullptr, nullptr);
    if (n <= 0)
        return std::string();
    std::string s((size_t)n, '\0');
    ::WideCharToMultiByte(CP_UTF8, 0, w, len, &s[0], n, nullptr, nullptr);
    while (!s.empty() && s.back() == '\0')
        s.pop_back();
    return s;
}

//-----------------------------------------------------------------------------
// The window
//-----------------------------------------------------------------------------

HWND create_window(const wchar_t* class_name, const wchar_t* title,
                    int client_w, int client_h, WNDPROC wnd_proc)
{
    RECT work = { 0, 0, 1280, 800 };
    ::SystemParametersInfoA(SPI_GETWORKAREA, 0, &work, 0);

    // hCursor matters: a class with none never sets the cursor when the pointer
    // enters the client area, so whatever shape the last window put there stays
    // -- the sizing arrows from dragging this window's own border, or the busy
    // hourglass from whatever ran before. The window looks stuck when it is not.
    WNDCLASSEXW wc = { sizeof(wc), CS_OWNDC, wnd_proc, 0L, 0L,
                       ::GetModuleHandle(nullptr), nullptr,
                       // LoadCursorA: IDC_ARROW is an ANSI MAKEINTRESOURCE
                       // unless UNICODE is defined, and the handle is the same.
                       ::LoadCursorA(nullptr, IDC_ARROW), nullptr, nullptr,
                       class_name, nullptr };
    ::RegisterClassExW(&wc);

    RECT r = { 0, 0, client_w, client_h };
    ::AdjustWindowRect(&r, WS_OVERLAPPEDWINDOW, FALSE);

    HWND hwnd = ::CreateWindowW(class_name, title, WS_OVERLAPPEDWINDOW,
                                work.left + 40, work.top + 40,
                                r.right - r.left, r.bottom - r.top,
                                nullptr, nullptr, wc.hInstance, nullptr);
    if (!hwnd)
    {
        printf("dil: cannot create a window\n");
        return nullptr;
    }

    ::ShowWindow(hwnd, SW_SHOWDEFAULT);
    ::UpdateWindow(hwnd);
    return hwnd;
}

bool create_gl(HWND hwnd, HDC& dc, HGLRC& rc)
{
    dc = ::GetDC(hwnd);

    PIXELFORMATDESCRIPTOR pfd = {};
    pfd.nSize      = sizeof(pfd);
    pfd.nVersion   = 1;
    pfd.dwFlags    = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
    pfd.iPixelType = PFD_TYPE_RGBA;
    pfd.cColorBits = 32;
    pfd.cAlphaBits = 8;   // as set_gl_pixel_format(): one format for the shared context

    const int pf = ::ChoosePixelFormat(dc, &pfd);
    if (pf == 0 || !::SetPixelFormat(dc, pf, &pfd))
    {
        ::ReleaseDC(hwnd, dc);
        dc = nullptr;
        return false;
    }

    rc = ::wglCreateContext(dc);
    if (!rc)
        return false;

    return ::wglMakeCurrent(dc, rc) != FALSE;
}

bool set_gl_pixel_format(HDC dc)
{
    PIXELFORMATDESCRIPTOR pfd = {};
    pfd.nSize      = sizeof(pfd);
    pfd.nVersion   = 1;
    pfd.dwFlags    = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
    pfd.iPixelType = PFD_TYPE_RGBA;
    pfd.cColorBits = 32;
    pfd.cAlphaBits = 8;   // a see-through popup's corners are its alpha
    const int pf = ::ChoosePixelFormat(dc, &pfd);
    return pf != 0 && ::SetPixelFormat(dc, pf, &pfd);
}

void destroy_window(HWND hwnd, const wchar_t* class_name, HDC dc, HGLRC rc)
{
    ::wglMakeCurrent(nullptr, nullptr);
    if (rc)
        ::wglDeleteContext(rc);
    if (hwnd && dc)
        ::ReleaseDC(hwnd, dc);
    if (hwnd)
        ::DestroyWindow(hwnd);
    ::UnregisterClassW(class_name, ::GetModuleHandle(nullptr));
}

void enable_dpi_awareness()
{
    // Per-monitor v2 where available (Windows 10 1703+); DPI-aware without it
    // otherwise; best effort either way, since a host that cannot get either
    // still runs, just scaled by whatever the desktop is doing.
    using SetCtx = BOOL(WINAPI*)(HANDLE);
    if (HMODULE user32 = ::GetModuleHandleW(L"user32.dll"))
        if (auto set_ctx = (SetCtx)::GetProcAddress(user32, "SetProcessDpiAwarenessContext"))
            if (set_ctx((HANDLE)-4 /* DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2 */))
                return;
    ::SetProcessDPIAware();
}

int dpi_for_window(HWND hwnd)
{
    using GetDpi = UINT(WINAPI*)(HWND);
    if (HMODULE user32 = ::GetModuleHandleW(L"user32.dll"))
        if (auto get_dpi = (GetDpi)::GetProcAddress(user32, "GetDpiForWindow"))
            if (hwnd)
                if (UINT d = get_dpi(hwnd))
                    return (int)d;
    HDC screen = ::GetDC(nullptr);
    const int d = screen ? ::GetDeviceCaps(screen, LOGPIXELSX) : 96;
    if (screen)
        ::ReleaseDC(nullptr, screen);
    return d > 0 ? d : 96;
}

//-----------------------------------------------------------------------------
// Pointer input
//-----------------------------------------------------------------------------

namespace {

// What a mouse button's message says is held: Shift and Ctrl from its wParam,
// Alt and the Windows key as the thread's input state has them at this message.
int mouse_mods(WPARAM wp)
{
    int m = 0;
    if (wp & MK_SHIFT)                       m |= dil::keys::ShiftModifier;
    if (wp & MK_CONTROL)                     m |= dil::keys::ControlModifier;
    if (::GetKeyState(VK_MENU) & 0x8000)     m |= dil::keys::AltModifier;
    if ((::GetKeyState(VK_LWIN) | ::GetKeyState(VK_RWIN)) & 0x8000)
        m |= dil::keys::MetaModifier;
    return m;
}

} // namespace

bool pointer_message(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, PointerInput& in)
{
    switch (msg)
    {
    case WM_MOUSEMOVE:
        in.x     = (float)GET_X_LPARAM(lp);
        in.y     = (float)GET_Y_LPARAM(lp);
        in.valid = true;
        return true;

    case WM_LBUTTONDOWN:
    case WM_LBUTTONUP:
    {
        const bool  down = msg == WM_LBUTTONDOWN;
        const float x    = (float)GET_X_LPARAM(lp);
        const float y    = (float)GET_Y_LPARAM(lp);
        if (down)
            ::SetCapture(hwnd);
        else
            ::ReleaseCapture();
        in.left_down = down;
        in.x         = x;   // a click can arrive without a move before it
        in.y         = y;
        in.valid     = true;
        // Bounded, so a frame that never comes cannot grow this without end;
        // 256 transitions is far more than a hand can produce between frames.
        if (in.changes.size() < 256)
            in.changes.push_back({ down, x, y, dil::kLeftButton, mouse_mods(wp) });
        if (in.on_button)
            in.on_button(down, x, y);
        return true;
    }

    case WM_RBUTTONDOWN:
    case WM_RBUTTONUP:
    case WM_MBUTTONDOWN:
    case WM_MBUTTONUP:
    {
        if (msg == WM_RBUTTONDOWN)
            in.right_clicked = true;
        if (!in.all_buttons)
            return msg == WM_RBUTTONDOWN;
        const bool    down   = msg == WM_RBUTTONDOWN || msg == WM_MBUTTONDOWN;
        const uint8_t button = (msg == WM_RBUTTONDOWN || msg == WM_RBUTTONUP) ? dil::kRightButton
                                                                             : dil::kMiddleButton;
        const float x = (float)GET_X_LPARAM(lp);
        const float y = (float)GET_Y_LPARAM(lp);
        if (down)
            ::SetCapture(hwnd);
        else if (!(wp & (MK_LBUTTON | MK_RBUTTON | MK_MBUTTON)))
            ::ReleaseCapture();
        in.x     = x;
        in.y     = y;
        in.valid = true;
        if (in.changes.size() < 256)
            in.changes.push_back({ down, x, y, button, mouse_mods(wp) });
        return true;
    }

    case WM_MOUSEWHEEL:
        in.wheel_y += (float)GET_WHEEL_DELTA_WPARAM(wp) / (float)WHEEL_DELTA;
        in.wheel_mods = mouse_mods(wp);
        return true;

    case WM_MOUSEHWHEEL:
        in.wheel_x += (float)GET_WHEEL_DELTA_WPARAM(wp) / (float)WHEEL_DELTA;
        in.wheel_mods = mouse_mods(wp);
        return true;
    }
    return false;
}

//-----------------------------------------------------------------------------
// Touch and pen
//-----------------------------------------------------------------------------

namespace {

// The contacts DIL has been told are down, so a cancel can end each.
struct Contact
{
    UINT32               pointer = 0;
    dil::PointerDevice   device  = dil::PointerDevice::Touch;
    float                x = 0.0f, y = 0.0f;
    dil::input::Session* session = nullptr;   // the window it went down in
};
std::vector<Contact> g_contacts;

// Every contact down in `session`'s window is over: cancelled, not released --
// a release is a click on whatever is under the finger. The other windows'
// contacts stay, so their releases still find them.
void cancel_contacts(double t, dil::input::Session* session)
{
    bool had = false;
    for (size_t i = g_contacts.size(); i-- > 0;)
        if (g_contacts[i].session == session)
        {
            g_contacts.erase(g_contacts.begin() + (std::ptrdiff_t)i);
            had = true;
        }
    if (had)
        dil::input::cancel(t, session);
}

Contact* contact_of(UINT32 id)
{
    for (Contact& c : g_contacts)
        if (c.pointer == id)
            return &c;
    return nullptr;
}

void erase_contact(UINT32 id)
{
    for (size_t i = 0; i < g_contacts.size(); ++i)
        if (g_contacts[i].pointer == id)
        {
            g_contacts.erase(g_contacts.begin() + (std::ptrdiff_t)i);
            return;
        }
}

} // namespace

bool touch_message(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, double t, void (*log)(const char* line),
                   dil::input::Session* session)
{
    (void)lp;
    if (msg != WM_POINTERDOWN && msg != WM_POINTERUPDATE && msg != WM_POINTERUP &&
        msg != WM_POINTERCAPTURECHANGED && msg != WM_POINTERLEAVE && msg != WM_POINTERENTER)
        return false;

    const UINT32 id = GET_POINTERID_WPARAM(wp);
    POINTER_INPUT_TYPE type = PT_POINTER;
    const BOOL got_type = ::GetPointerType(id, &type);
    if (log && msg == WM_POINTERDOWN)
    {
        char l[96];
        snprintf(l, sizeof l, "pointer %u down, type %d (%s)", (unsigned)id, (int)type, got_type ? "ok" : "no type");
        log(l);
    }
    if (!got_type || (type != PT_TOUCH && type != PT_PEN))
        return false;   // the mouse: the legacy messages carry it

    const dil::PointerDevice dev = type == PT_PEN ? dil::PointerDevice::Stylus : dil::PointerDevice::Touch;

    POINTER_INFO info{};
    if (!::GetPointerInfo(id, &info))
        return true;
    POINT pt = info.ptPixelLocation;
    ::ScreenToClient(hwnd, &pt);
    const float x = (float)pt.x, y = (float)pt.y;

    // Pressure, 0..1024 from the digitiser; a touch screen that reports none is
    // full pressure, as DIL's own default is.
    float pressure = 1.0f;
    if (type == PT_PEN)
    {
        POINTER_PEN_INFO pen{};
        if (::GetPointerPenInfo(id, &pen) && (pen.penMask & PEN_MASK_PRESSURE))
            pressure = (float)pen.pressure / 1024.0f;
    }
    else
    {
        POINTER_TOUCH_INFO touch{};
        if (::GetPointerTouchInfo(id, &touch) && (touch.touchMask & TOUCH_MASK_PRESSURE) && touch.pressure > 0)
            pressure = (float)touch.pressure / 1024.0f;
    }
    if (pressure > 1.0f)
        pressure = 1.0f;

    // DIL's id for a contact is small and never 0, which is the mouse's.
    const int did = (int)(id & 0xFFFF) + 1;

    char line[160];
    switch (msg)
    {
    case WM_POINTERDOWN:
        // Windows hands pointer ids out again: one still listed is an old
        // contact whose end never came here, and this press is its own now.
        if (Contact* c = contact_of(id))
            *c = Contact{ id, dev, x, y, session };
        else
            g_contacts.push_back({ id, dev, x, y, session });
        dil::input::press(did, x, y, t, dev, dil::kLeftButton, pressure, session);
        if (log)
        {
            snprintf(line, sizeof line, "%s down id %d at %.0f,%.0f pressure %.2f", type == PT_PEN ? "pen" : "touch",
                     did, (double)x, (double)y, (double)pressure);
            log(line);
        }
        return true;

    case WM_POINTERUPDATE:
        if (IS_POINTER_INCONTACT_WPARAM(wp) && contact_of(id))
        {
            contact_of(id)->x = x;
            contact_of(id)->y = y;
            dil::input::move(did, x, y, t, dev, pressure, session);
        }
        else if (type == PT_PEN && !IS_POINTER_INCONTACT_WPARAM(wp))
            dil::input::hover(x, y, t, dev, session);
        return true;

    case WM_POINTERUP:
        if (contact_of(id))
        {
            dil::input::release(did, x, y, t, dev, dil::kLeftButton, session);
            erase_contact(id);
            if (log)
            {
                snprintf(line, sizeof line, "%s up id %d at %.0f,%.0f", type == PT_PEN ? "pen" : "touch", did,
                         (double)x, (double)y);
                log(line);
            }
        }
        return true;

    case WM_POINTERCAPTURECHANGED:
        // The system took the contact away (another window, a palm): the
        // gesture is cancelled, as a cancel -- it was
        // released here, which clicked the Button under the finger.
        if (const Contact* c = contact_of(id))
            cancel_contacts(t, c->session);
        return true;

    case WM_POINTERLEAVE:
        if (type == PT_PEN)
            dil::input::leave(t, session);
        return true;

    default:
        return true;
    }
}

void touch_reset(double t, dil::input::Session* session)
{
    cancel_contacts(t, session);
}

void feed_pointer(PointerInput& in, uint8_t& held, dil::Vec2& at, bool& hovering, double t,
                  dil::input::Session* session)
{
    // One mouse, one point: the first button down presses it, and only that
    // button's release lets it go; another pressed meanwhile is part of it.
    for (const PointerInput::Change& c : in.changes)
    {
        const uint8_t b = c.button ? c.button : dil::kLeftButton;
        if (c.down)
        {
            if (held)
                continue;
            if (c.mods >= 0)
                dil::input::set_held_modifiers(c.mods, session);
            dil::input::press(0, c.x, c.y, t, dil::PointerDevice::Mouse, b, 1.0f, session);
            held     = b;
            at       = dil::Vec2(c.x, c.y);
            hovering = false;
        }
        else
        {
            if (held != b)
                continue;
            if (c.x != at.x || c.y != at.y)
                dil::input::move(0, c.x, c.y, t, dil::PointerDevice::Mouse, 1.0f, session);
            dil::input::release(0, c.x, c.y, t, dil::PointerDevice::Mouse, b, session);
            held = 0;
            at   = dil::Vec2(c.x, c.y);
            // Let go, the pointer is over what it released on: hovering, so a
            // leave straight after (the first move already outside the window,
            // as after a click on a taskbar button) is told. Without it the
            // hover stayed until some other frame cleared it, seconds later.
            hovering = true;
        }
    }
    in.changes.clear();

    if (in.valid && (in.x != at.x || in.y != at.y))
    {
        if (held)
            dil::input::move(0, in.x, in.y, t, dil::PointerDevice::Mouse, 1.0f, session);
        else
        {
            dil::input::hover(in.x, in.y, t, dil::PointerDevice::Mouse, session);
            hovering = true;
        }
        at = dil::Vec2(in.x, in.y);
    }
    in.right_clicked = false;

    if (in.wheel_x != 0.0f || in.wheel_y != 0.0f)
    {
        // What the message said was held: Ctrl pressed while another window
        // had the keyboard never reached this one as a key.
        if (in.wheel_mods >= 0)
            dil::input::set_held_modifiers(in.wheel_mods, session);
        dil::input::wheel(in.x, in.y, in.wheel_x, in.wheel_y, t, session);
        in.wheel_x = in.wheel_y = 0.0f;
    }
}

//-----------------------------------------------------------------------------
// The input method
//-----------------------------------------------------------------------------

namespace {

HWND       g_ime_hwnd   = nullptr;   // the host's own window
HWND       g_ime_active = nullptr;   // the one composing for g_ime_target
TextInput* g_ime_target = nullptr;
HWND (*g_ime_window_for)(const dil::Item*, POINT&) = nullptr;

// The window composing for `e`, and how far the caret it reports is from
// that window's client area.
HWND ime_window(TextInput& e, POINT& offset)
{
    offset = POINT{ 0, 0 };
    if (g_ime_window_for)
        if (HWND h = g_ime_window_for(&e, offset))
            return h;
    offset = POINT{ 0, 0 };
    return g_ime_hwnd;
}

std::u32string composition(HIMC ctx, DWORD what)
{
    const LONG bytes = ::ImmGetCompositionStringW(ctx, what, nullptr, 0);
    if (bytes <= 0)
        return std::u32string();
    std::wstring w((size_t)bytes / sizeof(wchar_t), L'\0');
    ::ImmGetCompositionStringW(ctx, what, &w[0], (DWORD)bytes);
    return dil::utf32_of(narrow(w.c_str(), (int)w.size()));
}

void ime_show_hook(TextInput& e)
{
    g_ime_target = &e;
    POINT      offset;
    const HWND h = ime_window(e, offset);
    if (g_ime_active && g_ime_active != h)
        ::ImmAssociateContextEx(g_ime_active, nullptr, 0);
    g_ime_active = h;
    if (h)
        ::ImmAssociateContextEx(h, nullptr, IACE_DEFAULT);
}

void ime_hide_hook(TextInput& e)
{
    if (g_ime_target != &e)
        return;
    g_ime_target = nullptr;
    const HWND h = g_ime_active;
    g_ime_active = nullptr;
    if (!h || !::IsWindow(h))
        return;
    // Composition ends with the focus: what was being composed is dropped, and
    // the window has no context until an editor takes one again.
    if (HIMC ctx = ::ImmGetContext(h))
    {
        ::ImmNotifyIME(ctx, NI_COMPOSITIONSTR, CPS_CANCEL, 0);
        ::ImmReleaseContext(h, ctx);
    }
    ::ImmAssociateContextEx(h, nullptr, 0);
}

// Once a frame while an editor has focus: the candidate list goes beside its caret.
void ime_poll_hook(TextInput& e)
{
    if (g_ime_target != &e || !g_ime_active || !::IsWindow(g_ime_active))
        return;
    HIMC ctx = ::ImmGetContext(g_ime_active);
    if (!ctx)
        return;
    POINT offset;
    ime_window(e, offset);
    dil::Rect r = e.ime_caret_rect();
    r.x += (float)offset.x;
    r.y += (float)offset.y;
    POINT           p = { (LONG)r.x, (LONG)r.y };
    COMPOSITIONFORM cf{};
    cf.dwStyle      = CFS_POINT;
    cf.ptCurrentPos = p;
    ::ImmSetCompositionWindow(ctx, &cf);
    CANDIDATEFORM cand{};
    cand.dwIndex      = 0;
    cand.dwStyle      = CFS_EXCLUDE;
    cand.ptCurrentPos = p;
    cand.rcArea       = RECT{ (LONG)r.x, (LONG)r.y, (LONG)r.x + 1, (LONG)(r.y + r.h) };
    ::ImmSetCandidateWindow(ctx, &cand);
    ::ImmReleaseContext(g_ime_active, ctx);
}

} // namespace

void ime_install(HWND hwnd)
{
    g_ime_hwnd = hwnd;
    dil::desktop::ImeHooks hooks;
    hooks.show = &ime_show_hook;
    hooks.hide = &ime_hide_hook;
    hooks.poll = &ime_poll_hook;
    dil::desktop::set_ime_hooks(hooks);
    // No input method until an editor takes focus.
    ::ImmAssociateContextEx(hwnd, nullptr, 0);
}

void set_ime_window(HWND (*window_for)(const dil::Item* editor, POINT& offset))
{
    g_ime_window_for = window_for;
}

bool ime_message(HWND hwnd, UINT msg, WPARAM, LPARAM lp, LRESULT& result)
{
    result = 0;
    switch (msg)
    {
    // The composition is drawn by the editor, inline; the system's own window
    // for it is what returning 0 (rather than DefWindowProc) suppresses.
    case WM_IME_STARTCOMPOSITION:
        return true;

    case WM_IME_ENDCOMPOSITION:
        if (g_ime_target)
            g_ime_target->set_preedit(std::u32string());
        return true;

    case WM_IME_COMPOSITION:
    {
        HIMC ctx = ::ImmGetContext(hwnd);
        if (!ctx)
            return true;
        if (g_ime_target)
        {
            if (lp & GCS_RESULTSTR)
            {
                const std::u32string done = composition(ctx, GCS_RESULTSTR);
                g_ime_target->set_preedit(std::u32string());
                if (!done.empty())
                    g_ime_target->commit(done);
            }
            if (lp & GCS_COMPSTR)
                g_ime_target->set_preedit(composition(ctx, GCS_COMPSTR));
            else if (!(lp & GCS_RESULTSTR))
                g_ime_target->set_preedit(std::u32string());
        }
        ::ImmReleaseContext(hwnd, ctx);
        return true;
    }
    }
    return false;
}

//-----------------------------------------------------------------------------
// Keys
//-----------------------------------------------------------------------------

int key_from_vk(WPARAM vk, bool extended, bool shift, bool& keypad)
{
    using namespace dil::keys;
    keypad = false;
    if (vk >= 'A' && vk <= 'Z') return (int)vk;
    if (vk >= '0' && vk <= '9') return (int)vk;
    if (vk >= VK_NUMPAD0 && vk <= VK_NUMPAD9)
    {
        keypad = true;
        return '0' + (int)(vk - VK_NUMPAD0);
    }
    if (vk >= VK_F1 && vk <= VK_F24) return Key_F1 + (int)(vk - VK_F1);
    switch (vk)
    {
    case VK_ESCAPE:         return Key_Escape;
    case VK_TAB:            return shift ? Key_Backtab : Key_Tab;
    case VK_BACK:           return Key_Backspace;
    case VK_RETURN:         keypad = extended; return extended ? Key_Enter : Key_Return;
    case VK_INSERT:         return Key_Insert;
    case VK_DELETE:         return Key_Delete;
    case VK_PAUSE:          return Key_Pause;
    case VK_SNAPSHOT:       return Key_Print;
    case VK_HOME:           return Key_Home;
    case VK_END:            return Key_End;
    case VK_LEFT:           return Key_Left;
    case VK_UP:              return Key_Up;
    case VK_RIGHT:           return Key_Right;
    case VK_DOWN:            return Key_Down;
    case VK_PRIOR:           return Key_PageUp;
    case VK_NEXT:            return Key_PageDown;
    case VK_SHIFT:           return Key_Shift;
    case VK_CONTROL:         return Key_Control;
    case VK_MENU:            return Key_Alt;
    case VK_LWIN:
    case VK_RWIN:            return Key_Meta;
    case VK_CAPITAL:         return Key_CapsLock;
    case VK_NUMLOCK:         return Key_NumLock;
    case VK_APPS:            return Key_Menu;
    case VK_BROWSER_BACK:    return Key_Back;
    case VK_BROWSER_FORWARD: return Key_Forward;
    case VK_VOLUME_DOWN:     return Key_VolumeDown;
    case VK_VOLUME_MUTE:     return Key_VolumeMute;
    case VK_VOLUME_UP:       return Key_VolumeUp;
    case VK_SPACE:           return Key_Space;
    case VK_MULTIPLY:        keypad = true; return '*';
    case VK_ADD:             keypad = true; return '+';
    case VK_SUBTRACT:        keypad = true; return '-';
    case VK_DECIMAL:         keypad = true; return '.';
    case VK_DIVIDE:          keypad = true; return '/';
    default:                 break;
    }
    // Punctuation: what the key types unshifted, which is how it is named.
    const UINT raw  = ::MapVirtualKeyW((UINT)vk, MAPVK_VK_TO_CHAR);
    const bool dead = (raw & 0x80000000u) != 0;
    const UINT ch   = raw & 0x7fffffff;
    if (ch > 0x20 && ch < 0x7f)
        return dil::ascii::upper((int)ch);
    // A key of its own beyond ASCII (ABNT2's c-cedilla, a German umlaut): it is named by its upper case,
    // Key_Ccedilla. Without this it had no key, and only its WM_CHAR reached the app, with key 0.
    if (!dead && ch >= 0xA0 && ch <= 0xFFFF && !(ch >= 0xD800 && ch <= 0xDFFF))
        return (int)dil::ucase::to_upper(ch);
    return 0;
}

namespace {

// The WM_CHAR a key-down peeked and typed itself (0 for none): char_message()
// swallows it when it comes, and types any other.
WPARAM  g_char_taken = 0;
wchar_t g_char_high  = 0;   // the first half of a surrogate pair, waiting for its second

bool high_surrogate(WPARAM c) { return c >= 0xD800 && c <= 0xDBFF; }
bool low_surrogate(WPARAM c) { return c >= 0xDC00 && c <= 0xDFFF; }

} // namespace

void queued_char(HWND hwnd, char text[8])
{
    text[0] = 0;
    MSG pending;
    const bool chr = ::PeekMessageW(&pending, hwnd, WM_CHAR, WM_CHAR, PM_NOREMOVE) != FALSE;
    if (chr || ::PeekMessageW(&pending, hwnd, WM_SYSCHAR, WM_SYSCHAR, PM_NOREMOVE))
    {
        // Half a surrogate pair is no character: the pair comes as two
        // WM_CHARs, and char_message() types it whole.
        if (high_surrogate(pending.wParam) || low_surrogate(pending.wParam))
            return;
        const wchar_t wide = (wchar_t)pending.wParam;
        ::WideCharToMultiByte(CP_UTF8, 0, &wide, 1, text, 7, nullptr, nullptr);
        if (chr)
            g_char_taken = pending.wParam;
    }
}

bool char_message(UINT msg, WPARAM wp, double t, dil::input::Session* session)
{
    if (msg != WM_CHAR)
        return false;
    if (g_char_taken && wp == g_char_taken)
    {
        g_char_taken = 0;   // its key-down typed it
        return true;
    }
    g_char_taken = 0;

    wchar_t w[2];
    int     n = 0;
    if (high_surrogate(wp))
    {
        g_char_high = (wchar_t)wp;
        return true;
    }
    if (low_surrogate(wp))
    {
        if (!g_char_high)
            return true;   // a second half with no first: nothing to type
        w[0] = g_char_high;
        w[1] = (wchar_t)wp;
        n    = 2;
    }
    else
    {
        if (wp < 0x20 || wp == 0x7f)
        {
            g_char_high = 0;
            return true;   // a control character types nothing; its key said what it does
        }
        w[0] = (wchar_t)wp;
        n    = 1;
    }
    g_char_high = 0;

    char text[8] = {};
    if (::WideCharToMultiByte(CP_UTF8, 0, w, n, text, 7, nullptr, nullptr) <= 0)
        return true;
    dil::input::key(true, 0, 0, text, false, t, session);
    dil::input::key(false, 0, 0, "", false, t, session);
    return true;
}

uint32_t key_message(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, double t,
                     const KeyOptions& options, int* key_out, dil::input::Session* session)
{
    if (key_out)
        *key_out = 0;
    if (options.skip_f5_f12 && (wp == VK_F5 || wp == VK_F12))
        return 0;

    const bool down   = msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN;
    const bool repeat = down && (lp & (1 << 30)) != 0;
    if (down)
        g_char_taken = 0;   // what this key types, if it types, is peeked below
    // The key as it came, to an app's probe (dil_key_probe.h); `waited_ms` is how
    // far behind its making it is handled -- a busy frame thread shows there.
    dil::keyprobe::RawKey raw;
    raw.code      = (uint32_t)wp;
    raw.down      = down;
    raw.repeat    = repeat;
    raw.made_ms   = (uint32_t)::GetMessageTime();
    raw.waited_ms = ::GetTickCount() - raw.made_ms;
    if (raw.waited_ms > 0x7fffffffu)
        raw.waited_ms = 0;   // a message stamped just ahead of the tick read
#if defined(DIL_KEY_DEBOUNCE) && DIL_KEY_DEBOUNCE
    // KEY_DEBOUNCE [ms] (dil_windows_optin.cmake; DIL_KEY_DEBOUNCE is the ms, 40 by
    // default): a press of a key that starts within kBounceMs of that key's
    // release is its switch bouncing, not a finger -- dropped, and its release
    // with it. Per virtual key; a key pressed in one window and released in
    // another is still the one key.
    //
    // Two clocks. The gap is timed by QueryPerformanceCounter as each message is
    // handled: to the microsecond, and right whenever the messages arrive as they
    // are made (well under a millisecond here). The input's own time
    // (GetMessageTime) moves in steps of the system tick, ~15.6 ms -- alone, a
    // 17 ms bounce read as 16 or as 31 ms and a 30 ms setting caught it or not by
    // chance (2026-11-21). It is kept as the check for a thread that was busy:
    // a release and a press made well apart but handled back to back are a real
    // press, which the message times show (their gap past the setting by more
    // than a tick).
    {
        constexpr double kBounceMs = (double)DIL_KEY_DEBOUNCE;
        constexpr DWORD  kTickMs   = 16;   // GetMessageTime's step, rounded up
        static LARGE_INTEGER freq;
        if (!freq.QuadPart)
            ::QueryPerformanceFrequency(&freq);
        LARGE_INTEGER qpc;
        ::QueryPerformanceCounter(&qpc);
        const double qms = (double)qpc.QuadPart * 1000.0 / (double)freq.QuadPart;
        static double   up_qms[256];     // the key's last release, handled (QPC ms)
        static DWORD    up_at[256];      // ...and made (message time)
        static bool     up_seen[256];    // ...and that there was one
        static bool     bouncing[256];   // a bounce's press was dropped: drop its release
        const DWORD     now = (DWORD)::GetMessageTime();
        if (wp < 256)
        {
            if (down && !repeat && up_seen[wp] && qms - up_qms[wp] < kBounceMs &&
                now - up_at[wp] <= (DWORD)kBounceMs + kTickMs)
            {
                bouncing[wp] = true;
                char swallow[8];
                queued_char(hwnd, swallow);   // what it would type goes with it (char_message skips it)
                raw.dropped = true;
                dil::keyprobe::note(raw);
                return 0;
            }
            if (!down)
            {
                up_qms[wp]  = qms;
                up_at[wp]   = now;
                up_seen[wp] = true;
                if (bouncing[wp])
                {
                    bouncing[wp] = false;
                    raw.dropped  = true;
                    dil::keyprobe::note(raw);
                    return 0;
                }
            }
        }
    }
#endif
    dil::keyprobe::note(raw);
    int mods = 0;
    if (::GetKeyState(VK_SHIFT) & 0x8000)   mods |= dil::keys::ShiftModifier;
    if (::GetKeyState(VK_CONTROL) & 0x8000) mods |= dil::keys::ControlModifier;
    if (::GetKeyState(VK_MENU) & 0x8000)    mods |= dil::keys::AltModifier;
    if ((::GetKeyState(VK_LWIN) | ::GetKeyState(VK_RWIN)) & 0x8000)
        mods |= dil::keys::MetaModifier;

    bool      keypad = false;
    int       key    = key_from_vk(wp, (lp & (1 << 24)) != 0, (mods & dil::keys::ShiftModifier) != 0, keypad);

    // Alt+Left is Back, as it is in a browser and in Explorer. The Alt is
    // dropped so a handler for Back does not see a modified key.
    if (options.back_keys && wp == VK_LEFT && (mods & dil::keys::AltModifier) &&
        !(mods & (dil::keys::ControlModifier | dil::keys::ShiftModifier)) && !keypad)
    {
        key  = dil::keys::Key_Back;
        mods = 0;
    }

    if (!key)
        return 0;
    if (keypad)
        mods |= dil::keys::KeypadModifier;

    // What it types: the character TranslateMessage has already queued behind
    // this key. A dead key queues WM_DEADCHAR instead, and types nothing.
    char text[8] = {};
    if (down && key != dil::keys::Key_Back)
        queued_char(hwnd, text);

    if (key_out)
        *key_out = key;
    return dil::input::key(down, key, mods, text, repeat, t, session);
}

bool back_button_message(UINT msg, WPARAM wp, double t, dil::input::Session* session)
{
    if (msg != WM_XBUTTONDOWN && msg != WM_XBUTTONUP)
        return false;
    if (GET_XBUTTON_WPARAM(wp) != XBUTTON1)
        return false;
    // One key event on the press and one on the release, the way a Back key is
    // two: DIL acts on either half the same as on Android.
    dil::input::key(msg == WM_XBUTTONDOWN, dil::keys::Key_Back, 0, "", false, t, session);
    return true;
}

//-----------------------------------------------------------------------------
// Lifecycle
//-----------------------------------------------------------------------------

void size_lifecycle(HWND hwnd, WPARAM size_type)
{
    // Minimised is "suspended", so a screen's onSuspended and onActivated can
    // be tried without a phone.
    if (size_type == SIZE_MINIMIZED)
        dil::desktop::set_lifecycle(dil::app::State::Suspended);
    else if (dil::app::state() == dil::app::State::Suspended)
        dil::desktop::set_lifecycle(::GetForegroundWindow() == hwnd ? dil::app::State::Active
                                                                     : dil::app::State::Inactive);
}

void activate_lifecycle(WPARAM activate)
{
    if (!HIWORD(activate))   // not while minimised: WM_SIZE says that
        dil::desktop::set_lifecycle(LOWORD(activate) == WA_INACTIVE ? dil::app::State::Inactive
                                                                     : dil::app::State::Active);
}

namespace {
// Each window's shape; few windows, so a list. Absent: the arrow.
std::vector<std::pair<HWND, int>> g_cursors;

int cursor_of(HWND hwnd)
{
    for (const auto& c : g_cursors)
        if (c.first == hwnd)
            return c.second;
    return 0;
}

// Dil.CursorShape -> the system's. LoadCursorA: the IDC_ names are ANSI
// MAKEINTRESOURCEs. Shapes Windows has no cursor for take the nearest.
HCURSOR cursor_handle(int shape)
{
    LPCSTR id = IDC_ARROW;
    switch (shape) {
    case 1:  id = IDC_UPARROW; break;     // UpArrowCursor
    case 2:  id = IDC_CROSS; break;       // CrossCursor
    case 3:  id = IDC_WAIT; break;        // WaitCursor
    case 4:  id = IDC_IBEAM; break;       // IBeamCursor
    case 5:  id = IDC_SIZENS; break;      // SizeVerCursor
    case 6:  id = IDC_SIZEWE; break;      // SizeHorCursor
    case 7:  id = IDC_SIZENESW; break;    // SizeBDiagCursor
    case 8:  id = IDC_SIZENWSE; break;    // SizeFDiagCursor
    case 9:  id = IDC_SIZEALL; break;     // SizeAllCursor
    case 10: return nullptr;              // BlankCursor
    case 11: id = IDC_SIZENS; break;      // SplitVCursor
    case 12: id = IDC_SIZEWE; break;      // SplitHCursor
    case 13: id = IDC_HAND; break;        // PointingHandCursor
    case 14: id = IDC_NO; break;          // ForbiddenCursor
    case 15: id = IDC_HELP; break;        // WhatsThisCursor
    case 16: id = IDC_APPSTARTING; break; // BusyCursor
    case 17: case 18: id = IDC_SIZEALL; break;   // Open/ClosedHandCursor
    default: break;
    }
    return ::LoadCursorA(nullptr, id);
}
} // namespace

void show_cursor(HWND hwnd, int shape)
{
    if (!hwnd)
        return;
    if (shape < 0)
        shape = 0;
    if (cursor_of(hwnd) == shape)
        return;
    bool found = false;
    for (auto& c : g_cursors)
        if (c.first == hwnd)
        {
            c.second = shape;
            found    = true;
        }
    if (!found)
        g_cursors.emplace_back(hwnd, shape);
    // At once, where the pointer is over this window's client area: the next
    // WM_SETCURSOR only comes when it moves. Not while another window holds
    // the mouse (a drag going on elsewhere).
    POINT at{};
    if (!::GetCursorPos(&at) || ::WindowFromPoint(at) != hwnd)
        return;
    const HWND captured = ::GetCapture();
    if (captured && captured != hwnd)
        return;
    POINT in = at;
    RECT  rc{};
    if (::ScreenToClient(hwnd, &in) && ::GetClientRect(hwnd, &rc) && ::PtInRect(&rc, in))
        ::SetCursor(cursor_handle(shape));
}

bool cursor_message(HWND hwnd, LPARAM lp)
{
    const int shape = cursor_of(hwnd);
    if (LOWORD(lp) != HTCLIENT || shape == 0)
        return false;
    ::SetCursor(cursor_handle(shape));
    return true;
}

void forget_cursor(HWND hwnd)
{
    for (size_t i = 0; i < g_cursors.size(); ++i)
        if (g_cursors[i].first == hwnd)
        {
            g_cursors.erase(g_cursors.begin() + (long)i);
            return;
        }
}

bool own_window(HWND hwnd)
{
    if (!hwnd)
        return false;
    DWORD pid = 0;
    ::GetWindowThreadProcessId(hwnd, &pid);
    return pid == ::GetCurrentProcessId();
}

namespace {

// Which of the app's windows has the keyboard, for dil::windows: `who` (null
// for the app's own) when it is activated, none when the app lost it to
// another app's -- not when it went to another of ours, which says so itself.
void report_active(WPARAM activate, LPARAM other, const dil::WindowState* who)
{
    if (LOWORD(activate) != WA_INACTIVE)
        dil::windows::activated(who ? who : &dil::main_window());
    else if (!own_window((HWND)other))
        dil::windows::activated(nullptr);
}

void activate_window(WPARAM activate, LPARAM other, const dil::WindowState* who)
{
    report_active(activate, other, who);
    if (LOWORD(activate) == WA_INACTIVE && own_window((HWND)other))
        return;
    activate_lifecycle(activate);
}

} // namespace

void activate_lifecycle(WPARAM activate, LPARAM other)
{
    activate_window(activate, other, nullptr);
}

//-----------------------------------------------------------------------------
// Windows of their own: Window elements and popups
//-----------------------------------------------------------------------------

namespace {

std::vector<NativeWin*> g_wins;
const wchar_t*          g_class    = L"dil-window";
const char*             g_log_name = nullptr;
WindowBackend           g_backend  = {};
HWND                    g_owner    = nullptr;
bool                    g_registered = false;
// While a window's border or title bar is dragged: its frames (WindowBackend::modal_frame).
const UINT_PTR          kSizingFrameTimer = 0xD120;

// The window flags (the window type and the hints DIL knows).
constexpr int kTypeMask     = 0xFF;
constexpr int kTypeDialog   = 0x03;
constexpr int kTypeSheet    = 0x05;
constexpr int kTypeDrawer   = 0x07;
constexpr int kTypePopup    = 0x09;
constexpr int kTypeTool     = 0x0B;
constexpr int kTypeToolTip  = 0x0D;
constexpr int kTypeSplash   = 0x0F;
constexpr int kFrameless    = 0x800;
constexpr int kStaysOnTop   = 0x40000;

// What a .dil asked of a Window, kept for its next frame (NativeWin::pending).
constexpr uint32_t kWantX     = 1u << 0;
constexpr uint32_t kWantY     = 1u << 1;
constexpr uint32_t kWantW     = 1u << 2;
constexpr uint32_t kWantH     = 1u << 3;
constexpr uint32_t kWantVis   = 1u << 4;
constexpr uint32_t kWantRaise = 1u << 5;
constexpr uint32_t kWantFocus = 1u << 6;
constexpr uint32_t kWantLower = 1u << 7;
constexpr uint32_t kWantLimits = 1u << 8;   // its minimum/maximum size changed
constexpr uint32_t kWantDock   = 1u << 9;   // an AppBarWindow's edge, thickness or reserve changed
constexpr uint32_t kWantHold   = 1u << 10;  // ...its hideForFullScreen alone (appbar_apply_hold)
constexpr uint32_t kWantKeep   = 1u << 11;  // ...its autoHideHold alone (autohide_look)
// An auto-hide AppBarWindow's own timer: the wait before it goes. (Its slide
// is stepped by its frames: autohide_step.)
const UINT_PTR     kAutoHideWaitTimer  = 0xD121;

// AppBarWindow: the shell's callback message for every
// bar, and whether docking also corrects the monitor's work area.
UINT g_appbar_msg      = 0;
bool g_appbar_wa_fix   = false;
bool g_appbar_wa_busy  = false;   // inside our own SPI_SETWORKAREA: no re-entry
constexpr WPARAM kAppBarRedock = 0x7FFF;   // our own wParam on g_appbar_msg: dock again, after the message at hand
constexpr WPARAM kAppBarFullCheck = 0x7FFE;   // ...: the window in front moved or changed, look at it again (full_watch_*)

double now_seconds()
{
    if (g_backend.now)
        return g_backend.now();
    return (double)::GetTickCount64() / 1000.0;
}

void dirty()
{
    if (g_backend.dirty)
        g_backend.dirty();
}

NativeWin* win_for(HWND h)
{
    if (!h)
        return nullptr;
    for (NativeWin* nw : g_wins)
        if (nw->hwnd == h)
            return nw;
    return nullptr;
}

NativeWin* win_for(const dil::WindowState& w)
{
    for (NativeWin* nw : g_wins)
        if (nw->kind == NativeWin::Kind::Window && nw->w == &w)
            return nw;
    return nullptr;
}

NativeWin* win_for_session(const void* s)
{
    if (!s)
        return nullptr;
    for (NativeWin* nw : g_wins)
        if (!nw->dead && nw->session == s)
            return nw;
    return nullptr;
}

// The window whose frames run with `s`: the host's own for the screen's.
HWND hwnd_for_session(const void* s)
{
    if (!s)
        return g_owner;
    const NativeWin* nw = win_for_session(s);
    return nw ? nw->hwnd : nullptr;
}

// The window a Window's state stands for: the host's own for the app's.
HWND hwnd_for_state(const dil::WindowState* w)
{
    if (!w || w == &dil::main_window())
        return g_owner;
    const NativeWin* nw = win_for(*w);
    return nw ? nw->hwnd : nullptr;
}

// What owns a Window's window (dil_windows.h): the window of the Window it
// belongs to while that one is up, else the app's; none for an independent one.
HWND owner_hwnd(const dil::WindowState& w)
{
    if (w.independent)
        return nullptr;
    if (w.owner)
        if (const HWND h = hwnd_for_state(w.owner))
            return h;
    return g_owner;
}

// The window style a Window's flags ask for.
void styles_for(int flags, DWORD& style, DWORD& ex)
{
    const int type = flags & kTypeMask;
    ex = 0;
    if ((flags & kFrameless) || type == kTypePopup || type == kTypeToolTip || type == kTypeSplash)
        style = WS_POPUP | WS_BORDER;
    else if (type == kTypeTool)
    {
        style = WS_CAPTION | WS_SYSMENU | WS_THICKFRAME;
        ex |= WS_EX_TOOLWINDOW;
    }
    else if (type == kTypeDialog || type == kTypeSheet || type == kTypeDrawer)
        style = WS_CAPTION | WS_SYSMENU | WS_THICKFRAME;   // a dialog: no minimise, no maximise
    else
        style = WS_OVERLAPPEDWINDOW;
    if (flags & kFrameless)
        style &= ~(DWORD)WS_BORDER;
    // Dil.Tool stays a tool window when frameless too (the branch above took
    // it for its style): off the taskbar and Alt+Tab. A
    // launcher's menu, a flyout.
    if (type == kTypeTool)
        ex |= WS_EX_TOOLWINDOW;
    if (flags & kStaysOnTop)
        ex |= WS_EX_TOPMOST;
}

// The top-left of a window's client area, on the desktop.
POINT client_origin(HWND h)
{
    POINT o{ 0, 0 };
    if (h)
        ::ClientToScreen(h, &o);
    return o;
}

// Moves a window so its client area is `cw` x `ch` px with its top-left at
// `x`, `y` on the desktop -- or keeps where it is when `move` is false.
void place_client(HWND h, bool move, int x, int y, bool size, int cw, int ch)
{
    const DWORD style = (DWORD)::GetWindowLongPtrW(h, GWL_STYLE);
    const DWORD ex    = (DWORD)::GetWindowLongPtrW(h, GWL_EXSTYLE);
    RECT r{ 0, 0, cw, ch };
    ::AdjustWindowRectEx(&r, style, FALSE, ex);
    UINT f = SWP_NOZORDER | SWP_NOACTIVATE;
    if (!move)
        f |= SWP_NOMOVE;
    if (!size)
        f |= SWP_NOSIZE;
    ::SetWindowPos(h, nullptr, x + r.left, y + r.top, r.right - r.left, r.bottom - r.top, f);
}

// Where a Window, x and y unwritten, first goes: centred over the window that
// owns it (an independent one: the app's), inside the work area of that one's
// monitor.
void centre_over_owner(HWND owner, int ow, int oh, int& x, int& y)
{
    RECT own{ 0, 0, 1280, 800 };
    if (!owner)
        owner = g_owner;
    if (owner)
        ::GetWindowRect(owner, &own);
    MONITORINFO mi{ sizeof mi };
    mi.rcWork = own;
    ::GetMonitorInfoW(::MonitorFromRect(&own, MONITOR_DEFAULTTONEAREST), &mi);
    x = own.left + ((own.right - own.left) - ow) / 2;
    y = own.top + ((own.bottom - own.top) - oh) / 2;
    const RECT& wa = mi.rcWork;
    if (x + ow > wa.right) x = wa.right - ow;
    if (y + oh > wa.bottom) y = wa.bottom - oh;
    if (x < wa.left) x = wa.left;
    if (y < wa.top) y = wa.top;
}

float window_scale(const NativeWin& nw)
{
    const int main_dpi = dpi_for_window(g_owner);
    return dil::desktop::scale() * (float)nw.dpi / (float)(main_dpi > 0 ? main_dpi : 96);
}

// What the window says about a Window, read back by the .dil: where it is, in
// dp on the desktop, how big its client area is, and its visibility.
void report(NativeWin& nw)
{
    if (nw.kind != NativeWin::Kind::Window || !nw.w || !nw.hwnd)
        return;
    dil::WindowState& w = *nw.w;
    const float s = window_scale(nw);
    nw.reported_scale = s;
    if (::IsIconic(nw.hwnd))
    {
        dil::window_moved(w, w.x, w.y, w.width, w.height, 3);
        return;
    }
    RECT rc{};
    ::GetClientRect(nw.hwnd, &rc);
    const POINT o   = client_origin(nw.hwnd);
    // Not shown yet (made, or moved onto its screen, before its first frame):
    // the window is neither minimised nor maximised yet, and saying "normal"
    // here undid showMinimized() / showMaximized() asked of a new Window --
    // its first showing (native_window_presented()) then read 2. What was
    // asked stays until it is on screen (an app's saved sessions, 2026-12-01).
    const int   vis = !nw.shown && (w.visibility == 3 || w.visibility == 4) ? w.visibility
                    : nw.full ? 5 : ::IsZoomed(nw.hwnd) ? 4 : 2;
    dil::window_moved(w, (int)lroundf((float)o.x / s), (int)lroundf((float)o.y / s),
                      (int)lroundf((float)rc.right / s), (int)lroundf((float)rc.bottom / s), vis);
    w.placed = true;
}

//-----------------------------------------------------------------------------
// AppBarWindow: a Window docked to an edge of its monitor
//
// What an app (an app's files) learned the hard way is kept:
// ABM_SETPOS only when our strip really changed (the shell answers every SETPOS
// with ABN_POSCHANGED to every bar: re-issuing it unconditionally trembles for
// ever); the work area set silently, without SPIF_SENDCHANGE (a broadcast makes
// Explorer re-reserve its own strip under ours); and a full-screen app only
// counted on the bar's own monitor (ABN_FULLSCREENAPP is system-wide).
//-----------------------------------------------------------------------------

int      monitor_dpi(HMONITOR m);                    // below, with the screens
HMONITOR monitor_named(const std::string& name);    // ...the monitor of a dil::screen name, or null

// dp -> px on `mon`, as window_scale() is for a window on it.
float scale_on(HMONITOR mon)
{
    const int main_dpi = dpi_for_window(g_owner);
    const int dpi      = monitor_dpi(mon);
    return dil::desktop::scale() * (float)(dpi > 0 ? dpi : 96) / (float)(main_dpi > 0 ? main_dpi : 96);
}

void strip_for_edge(RECT& r, int edge, int t)
{
    switch (edge)
    {
    case ABE_LEFT:   r.right  = r.left + t;   break;
    case ABE_TOP:    r.bottom = r.top + t;    break;
    case ABE_RIGHT:  r.left   = r.right - t;  break;
    default:         r.top    = r.bottom - t; break;   // ABE_BOTTOM
    }
}

void carve_edge(RECT& r, int edge, int t)
{
    switch (edge)
    {
    case ABE_LEFT:   r.left   += t; break;
    case ABE_TOP:    r.top    += t; break;
    case ABE_RIGHT:  r.right  -= t; break;
    default:         r.bottom -= t; break;
    }
}

// Maximised windows on `mon` to `work`: a silent SPI_SETWORKAREA does not move
// them. Those already there are left alone (re-sizing them on every pass made
// them bounce while the shell re-docked its bars at start).
void refit_maximized(HMONITOR mon, const RECT& work)
{
    struct Ctx { HMONITOR mon; RECT work; } ctx{ mon, work };
    ::EnumWindows([](HWND h, LPARAM lp) -> BOOL {
        auto* c = (Ctx*)lp;
        if (::IsWindowVisible(h) && ::IsZoomed(h) && ::MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST) == c->mon)
        {
            RECT cur{};
            if (::GetWindowRect(h, &cur) && !::EqualRect(&cur, &c->work))
                ::SetWindowPos(h, nullptr, c->work.left, c->work.top, c->work.right - c->work.left,
                               c->work.bottom - c->work.top,
                               SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_ASYNCWINDOWPOS);
        }
        return TRUE;
    }, (LPARAM)&ctx);
}

// Snapped windows (IsWindowArranged) on `mon` whose edge stops within `margin`
// px of the work area's -- snapped against the old, larger reservation -- moved
// out to it, measured on what is seen of them (DWMWA_EXTENDED_FRAME_BOUNDS:
// a Chromium window's outer rect has an invisible border). A gap wider than
// that is a real snap division and stays.
void refit_arranged(HMONITOR mon, const RECT& work, int margin)
{
    using IsArranged = BOOL(WINAPI*)(HWND);
    static const IsArranged arranged = (IsArranged)::GetProcAddress(::GetModuleHandleW(L"user32.dll"), "IsWindowArranged");
    if (!arranged)
        return;
    struct Ctx { HMONITOR mon; RECT work; int margin; } ctx{ mon, work, margin };
    ::EnumWindows([](HWND h, LPARAM lp) -> BOOL {
        auto* c = (Ctx*)lp;
        if (!::IsWindowVisible(h) || ::IsIconic(h) || ::IsZoomed(h) || !arranged(h) ||
            ::MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST) != c->mon)
            return TRUE;
        RECT cur{};
        if (!::GetWindowRect(h, &cur))
            return TRUE;
        RECT seen = cur;
        ::DwmGetWindowAttribute(h, DWMWA_EXTENDED_FRAME_BOUNDS, &seen, sizeof seen);
        const RECT& w = c->work;
        RECT to = cur;
        if (seen.left - w.left > 0 && seen.left - w.left <= c->margin)         to.left   = w.left - (seen.left - cur.left);
        if (seen.top - w.top > 0 && seen.top - w.top <= c->margin)             to.top    = w.top - (seen.top - cur.top);
        if (w.right - seen.right > 0 && w.right - seen.right <= c->margin)     to.right  = w.right + (cur.right - seen.right);
        if (w.bottom - seen.bottom > 0 && w.bottom - seen.bottom <= c->margin) to.bottom = w.bottom + (cur.bottom - seen.bottom);
        if (!::EqualRect(&cur, &to))
            ::SetWindowPos(h, nullptr, to.left, to.top, to.right - to.left, to.bottom - to.top,
                           SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_ASYNCWINDOWPOS);
        return TRUE;
    }, (LPARAM)&ctx);
}

void appbar_tell(NativeWin& nw)
{
    if (nw.w && nw.w->appbar.changed && nw.w->ctx)
        nw.w->appbar.changed(nw.w->ctx);
    dirty();
}

// The Explorer that keeps the appbars: Shell_TrayWnd's process; 0 for none.
DWORD shell_pid()
{
    DWORD pid = 0;
    if (HWND tray = ::FindWindowW(L"Shell_TrayWnd", nullptr))
        ::GetWindowThreadProcessId(tray, &pid);
    return pid;
}

// Registered with another Explorer than the one up now (or none): the bar is
// unknown to the shell, and has to be registered again.
bool appbar_stale(const NativeWin& nw)
{
    return nw.ab_registered && nw.ab_shell_pid != shell_pid();
}

void appbar_remove(NativeWin& nw)
{
    if (!nw.ab_registered || !nw.hwnd)
    {
        nw.ab_registered = false;
        return;
    }
    APPBARDATA abd{ sizeof abd };
    abd.hWnd = nw.hwnd;
    ::SHAppBarMessage(ABM_REMOVE, &abd);
    nw.ab_registered = false;
    nw.ab_applied    = false;
    nw.ab_reserved   = false;
}

//-----------------------------------------------------------------------------
// AppBarWindow: auto-hide (WindowState::AppBar::auto_hide)
//
// The bar's window stays where it docks, reserving nothing; what is in sight
// of it is its window's region, from the strip left at the screen's edge
// (ah_part 0) to all of it (1) -- so the rest neither shows nor takes the
// pointer, on this monitor or the one beside it. Its control is told the part
// (shownPart), to draw its content slid by the rest.
//
// Whether it stays in sight is looked at as its window's input is fed
// (feed_native_window: every message of its own asks for a frame) and as a
// drag comes over it -- by events, never on a clock. The two timers are the
// wait before it goes and the slide's own frames.
//-----------------------------------------------------------------------------

// The bar a popup was opened from, through the popups between (a menu's
// submenu): null when it was opened from no bar.
NativeWin* bar_of_popup(NativeWin* p)
{
    for (int depth = 0; p && p->kind == NativeWin::Kind::Popup && depth < 16; ++depth)
        p = p->popup ? win_for_session(p->popup->owner_session()) : nullptr;
    return p && p->kind == NativeWin::Kind::Window && p->w && p->w->is_appbar() ? p : nullptr;
}

// A popup of the bar's is up (a menu, a column: not a tooltip, which lets the
// pointer through).
bool autohide_has_popup(const NativeWin& nw)
{
    for (NativeWin* p : g_wins)
        if (p->kind == NativeWin::Kind::Popup && !p->dead && p->popup && !p->popup->passive && bar_of_popup(p) == &nw)
            return true;
    return false;
}

// What keeps it in sight: the app's word, a button of its held (a drag begun
// on it), the pointer on it, a drag from another program over it, a popup of
// its own.
bool autohide_stays(const NativeWin& nw)
{
    return nw.w->appbar.hold_shown || nw.held != 0 || nw.tracking || nw.ah_drag || autohide_has_popup(nw);
}

// The part in sight made the window's region, and told to its control.
void autohide_show_part(NativeWin& nw)
{
    RECT rc{};
    ::GetClientRect(nw.hwnd, &rc);
    const int                       w  = rc.right, h = rc.bottom;
    const dil::WindowState::AppBar& ab = nw.w->appbar;
    if (!nw.ah_on || nw.ah_part >= 1.0f || w <= 0 || h <= 0)
    {
        if (nw.ah_clipped)
        {
            ::SetWindowRgn(nw.hwnd, nullptr, TRUE);
            nw.ah_clipped = false;
        }
    }
    else
    {
        const bool sideways = ab.edge == dil::WindowState::AppBar::Left || ab.edge == dil::WindowState::AppBar::Right;
        const int  across   = sideways ? w : h;
        const int  strip    = (std::min)(across, (std::max)(1, (int)lroundf(ab.hidden_strip * window_scale(nw))));
        const int  seen     = strip + (int)lroundf((float)(across - strip) * (std::max)(0.0f, nw.ah_part));
        RECT       r{ 0, 0, w, h };
        switch (ab.edge)
        {
        case dil::WindowState::AppBar::Left:  r.right  = seen;     break;
        case dil::WindowState::AppBar::Top:   r.bottom = seen;     break;
        case dil::WindowState::AppBar::Right: r.left   = w - seen; break;
        default:                              r.top    = h - seen; break;
        }
        // The region is the window's from here on (not deleted by us).
        ::SetWindowRgn(nw.hwnd, ::CreateRectRgnIndirect(&r), TRUE);
        nw.ah_clipped = true;
    }
    nw.stale = true;
    if (nw.w->appbar.shown_part != nw.ah_part)
    {
        nw.w->appbar.shown_part = nw.ah_part;
        appbar_tell(nw);
    }
    else
        dirty();
}

void autohide_slide_to(NativeWin& nw, float to)
{
    if (nw.ah_to == to && (nw.ah_sliding || nw.ah_part == to))
        return;
    nw.ah_to   = to;
    nw.ah_from = nw.ah_part;
    nw.ah_t0   = now_seconds();
    if (nw.w->appbar.slide_ms <= 0 || nw.ah_part == to)
    {
        nw.ah_sliding = false;
        nw.ah_part    = to;
        autohide_show_part(nw);
        return;
    }
    // Stepped by its frames from here (autohide_step), one asked for now. It
    // was a 10 ms timer's: steps at the system's tick, each one's region set
    // a frame before the picture that goes with it was shown.
    nw.ah_sliding = true;
    dirty();
    trace_appbar("bar %p: auto-hide: %s", (void*)nw.hwnd, to > 0.0f ? "into sight" : "out of sight");
}

// A step of its slide, at its frame's top: how far it is by the clock, the
// region for that, and another frame while it is still on its way.
void autohide_step(NativeWin& nw)
{
    if (!nw.ah_sliding)
        return;
    const float ms = (float)(std::max)(1, nw.w ? nw.w->appbar.slide_ms : 1);
    const float t  = (float)((now_seconds() - nw.ah_t0) * 1000.0) / ms;
    if (!nw.ah_on || !nw.w || t >= 1.0f)
    {
        nw.ah_sliding = false;
        nw.ah_part    = nw.ah_on ? nw.ah_to : 1.0f;
    }
    else
    {
        const float left = 1.0f - (std::max)(0.0f, t);
        nw.ah_part       = nw.ah_from + (nw.ah_to - nw.ah_from) * (1.0f - left * left * left);   // eased out
    }
    if (nw.w)
        autohide_show_part(nw);
    if (nw.ah_sliding)
        dirty();
}

// Whether it stays, looked at now: into sight at once, or -- nothing keeping
// it -- out of sight once its wait is over.
void autohide_look(NativeWin& nw)
{
    if (!nw.ah_on || !nw.hwnd || !nw.w)
        return;
    if (autohide_stays(nw))
    {
        if (nw.ah_waiting)
        {
            ::KillTimer(nw.hwnd, kAutoHideWaitTimer);
            nw.ah_waiting = false;
        }
        autohide_slide_to(nw, 1.0f);
    }
    else if (nw.ah_to > 0.0f && !nw.ah_waiting)
    {
        ::SetTimer(nw.hwnd, kAutoHideWaitTimer, (UINT)(std::max)((int)USER_TIMER_MINIMUM, nw.w->appbar.hide_delay_ms),
                   nullptr);
        nw.ah_waiting = true;
    }
}

void autohide_timer(NativeWin& nw, UINT_PTR id)
{
    if (id != kAutoHideWaitTimer)
        return;
    ::KillTimer(nw.hwnd, kAutoHideWaitTimer);
    nw.ah_waiting = false;
    if (nw.ah_on && nw.w && !autohide_stays(nw))
        autohide_slide_to(nw, 0.0f);
}

// Auto-hide on or off for a bar (appbar_dock). On: in sight until its first
// look finds nothing keeping it. Off: all of it there again, at once.
void autohide_set(NativeWin& nw, bool on)
{
    if (on == nw.ah_on)
        return;
    nw.ah_on = on;
    if (nw.ah_waiting)
        ::KillTimer(nw.hwnd, kAutoHideWaitTimer);
    nw.ah_waiting = nw.ah_sliding = false;
    nw.ah_part = nw.ah_from = nw.ah_to = 1.0f;
    autohide_show_part(nw);
    trace_appbar("bar %p: auto-hide %s", (void*)nw.hwnd, on ? "on" : "off");
}

// The drop target's word (dil_drop_win32.h): a drag from another program over
// a bar, or gone from it.
void autohide_external_drag(HWND hwnd, bool over)
{
    NativeWin* nw = win_for(hwnd);
    if (!nw || nw->kind != NativeWin::Kind::Window || !nw->w || nw->ah_drag == over)
        return;
    nw->ah_drag = over;
    autohide_look(*nw);
    dirty();
}

// What the system draws behind a see-through bar (WindowState::AppBar::backdrop):
// a blur or acrylic, through the window's accent policy -- undocumented
// (user32's SetWindowCompositionAttribute, attribute 19), and what works for a
// window that never takes activation: DWM's documented backdrops
// (DWMWA_SYSTEMBACKDROP_TYPE) draw their plain fallback colour behind an
// inactive window (an app tools\backdrop-probe.py, 2026-12-07). The bar's own
// colour, with its alpha, is drawn over it by its content.
void appbar_backdrop(NativeWin& nw)
{
    const int want = nw.see_through && nw.w ? nw.w->appbar.backdrop : 0;
    if (want == nw.ab_backdrop || !nw.hwnd)
        return;
    nw.ab_backdrop = want;
    struct AccentPolicy
    {
        int      state;
        int      flags;
        unsigned color;   // 0xAABBGGRR
        int      animation;
    };
    struct AttributeData
    {
        int    attribute;
        void*  data;
        SIZE_T size;
    };
    using SetAttribute = BOOL(WINAPI*)(HWND, AttributeData*);
    static const SetAttribute set =
        (SetAttribute)::GetProcAddress(::GetModuleHandleW(L"user32.dll"), "SetWindowCompositionAttribute");
    if (!set)
        return;
    // 3: blur behind. 4: acrylic, which draws nothing with no tint at all (the
    // faintest there is). 0: none.
    AccentPolicy  policy{ want == 1 ? 3 : want == 2 ? 4 : 0, 0, want == 2 ? 0x01000000u : 0u, 0 };
    AttributeData data{ 19 /* WCA_ACCENT_POLICY */, &policy, sizeof policy };
    const BOOL    ok = set(nw.hwnd, &data);
    trace_appbar("bar %p: backdrop %d -> %s", (void*)nw.hwnd, want, ok ? "set" : "REFUSED");
}

// Docks the bar: its strip on its monitor's edge, reserved with the shell when
// `reserve`, the window put there. Idempotent; `force` re-sends the strip.
void appbar_dock(NativeWin& nw, bool force = false)
{
    if (!nw.hwnd || !nw.w || !nw.w->docked())
        return;
    dil::WindowState&           w  = *nw.w;
    const dil::WindowState::AppBar& ab = w.appbar;
    // An auto-hide bar reserves nothing, but stays on the shell's list: it is
    // still told of a full-screen app (ABN_FULLSCREENAPP).
    const bool reserve = ab.reserve && !ab.auto_hide;
    const bool listed  = reserve || ab.auto_hide;

    // Its own screen when it names one -- not wherever the window happens to
    // be: Window's start-up may have put it on the app's screen first.
    HMONITOR mon = monitor_named(ab.screen);
    if (!mon)
        mon = ::MonitorFromWindow(nw.hwnd, MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO mi{ sizeof mi };
    if (!::GetMonitorInfoW(mon, &mi))
        return;
    const float s = scale_on(mon);
    const int   t = (std::max)(1, (int)lroundf(ab.thickness * s));
    nw.ab_scale   = window_scale(nw);
    RECT strip = mi.rcMonitor;
    strip_for_edge(strip, ab.edge, t);

    const bool same = nw.ab_applied && !force && nw.ab_edge == ab.edge && nw.ab_monitor == mon &&
                      ::EqualRect(&strip, &nw.ab_strip) && nw.ab_registered == listed && nw.ab_reserved == reserve;
    if (!same)
    {
        // A bar's styles, also for a window that opened before its control said
        // it was one (show() can open it ahead of AppBarWindow's onCompleted).
        const LONG_PTR st = ::GetWindowLongPtrW(nw.hwnd, GWL_STYLE);
        const LONG_PTR ex = ::GetWindowLongPtrW(nw.hwnd, GWL_EXSTYLE);
        const LONG_PTR want_st = (st & WS_VISIBLE) | WS_POPUP;
        const LONG_PTR want_ex = (ex & ~(LONG_PTR)(WS_EX_APPWINDOW | WS_EX_NOACTIVATE)) | WS_EX_TOOLWINDOW |
                                 WS_EX_TOPMOST | (ab.takes_focus ? 0 : WS_EX_NOACTIVATE);
        if (st != want_st)
            ::SetWindowLongPtrW(nw.hwnd, GWL_STYLE, want_st);
        if (ex != want_ex)
            ::SetWindowLongPtrW(nw.hwnd, GWL_EXSTYLE, want_ex);

        RECT at = strip;
        // A strip the shell holds for it and that it no longer reserves (it
        // turned auto-hide): given back by leaving the shell's list -- there
        // is no message for the strip alone -- and joined again below.
        if (nw.ab_registered && nw.ab_reserved && !reserve)
            appbar_remove(nw);
        if (listed && !nw.ab_registered)
        {
            APPBARDATA abd{ sizeof abd };
            abd.hWnd = nw.hwnd;
            if (!g_appbar_msg)
                g_appbar_msg = ::RegisterWindowMessageW(L"DilAppBarCallback");
            abd.uCallbackMessage = g_appbar_msg;
            nw.ab_registered     = ::SHAppBarMessage(ABM_NEW, &abd) != FALSE;
            nw.ab_shell_pid      = nw.ab_registered ? shell_pid() : 0;
            trace_appbar("bar %p: ABM_NEW -> %s", (void*)nw.hwnd, nw.ab_registered ? "registered" : "REFUSED");
        }
        if (reserve)
        {
            APPBARDATA abd{ sizeof abd };
            abd.hWnd  = nw.hwnd;
            abd.uEdge = (UINT)ab.edge;
            abd.rc    = strip;
            ::SHAppBarMessage(ABM_QUERYPOS, &abd);
            // QUERYPOS may have moved it off another bar; keep our thickness.
            strip_for_edge(abd.rc, ab.edge, t);

            ::SHAppBarMessage(ABM_SETPOS, &abd);
            at = abd.rc;
            // With the shell's own bars taken over (the work-area fix: the app
            // hid Windows' taskbar), the whole edge: the shell steered a
            // vertical bar clear of a hidden secondary taskbar, 60 px short of
            // the bottom (an app, a right bar on the second monitor). The work
            // area is the fix's to set.
            if (g_appbar_wa_fix)
            {
                if (ab.edge == dil::WindowState::AppBar::Left || ab.edge == dil::WindowState::AppBar::Right)
                {
                    at.top    = strip.top;
                    at.bottom = strip.bottom;
                }
                else
                {
                    at.left  = strip.left;
                    at.right = strip.right;
                }
            }
            trace_appbar("bar %p: ABM_SETPOS edge %u -> (%ld,%ld)-(%ld,%ld)%s", (void*)nw.hwnd, (unsigned)ab.edge, at.left,
                         at.top, at.right, at.bottom, force ? " (forced)" : "");
        }
        else if (!listed)
            appbar_remove(nw);
        nw.ab_reserved = reserve && nw.ab_registered;
        nw.ab_edge    = ab.edge;
        nw.ab_strip   = strip;
        nw.ab_monitor = mon;
        nw.ab_applied = true;
        ::SetWindowPos(nw.hwnd, HWND_TOPMOST, at.left, at.top, at.right - at.left, at.bottom - at.top,
                       SWP_NOACTIVATE | SWP_FRAMECHANGED);
        // Where it went, in dp on the desktop as a Window's x and y are.
        w.appbar.docked_x = (int)lroundf((float)at.left / s);
        w.appbar.docked_y = (int)lroundf((float)at.top / s);
        w.appbar.docked_w = (int)lroundf((float)(at.right - at.left) / s);
        w.appbar.docked_h = (int)lroundf((float)(at.bottom - at.top) / s);
        report(nw);
        appbar_tell(nw);
    }
    // Auto-hide switched, and its part in sight cut again (the strip's size
    // may be another: a dock at another scale, another thickness). The
    // backdrop a see-through bar asks for.
    autohide_set(nw, ab.auto_hide);
    if (nw.ah_on && !same)
        autohide_show_part(nw);
    appbar_backdrop(nw);

    // Every dock, not only a changed one: the shell re-stacks its own strip
    // under ours after display and work-area changes.
    if (g_appbar_wa_fix && reserve && !g_appbar_wa_busy)
    {
        RECT want = mi.rcMonitor;
        carve_edge(want, ab.edge, t);
        if (!::EqualRect(&mi.rcWork, &want))
        {
            trace_appbar("bar %p: work-area fix: (%ld,%ld)-(%ld,%ld) set to (%ld,%ld)-(%ld,%ld)", (void*)nw.hwnd,
                         mi.rcWork.left, mi.rcWork.top, mi.rcWork.right, mi.rcWork.bottom, want.left, want.top,
                         want.right, want.bottom);
            g_appbar_wa_busy = true;
            ::SystemParametersInfoW(SPI_SETWORKAREA, 0, &want, 0);
            refit_maximized(mon, want);
            refit_arranged(mon, want, t + 100);
            g_appbar_wa_busy = false;
        }
    }
}

// The shell's word about the bars (ABN_*), or our own "dock again".

// Whether the window in front really is full screen on the bar's monitor:
// the shell's ABN_FULLSCREENAPP alone is not to be trusted -- Explorer said
// it for Sublime Merge, a 1024x716 window, and the bar went (ManagedShell
// checks the window too). Its frame has to cover the whole monitor, and it
// is not the desktop nor one of this app's own windows.
//
// A maximized window covers its monitor too when the work area is the whole
// monitor: its invisible resize borders hang over every edge. So a maximized
// one counts only when its frame is exactly the monitor (a borderless app
// maximized to it, a video gone full screen), and then only while the work
// area is not the whole monitor -- or it counted already (Wisp's rule,
// ..\wisp\src\dock\logic.rs covers_screen).
//
// `win` (a top-level window) full screen on the bar's monitor, by that rule.
bool full_screen_on_bar_monitor(const NativeWin& nw, HWND win)
{
    if (!win || !::IsWindow(win) || !::IsWindowVisible(win) || ::IsIconic(win))
        return false;
    DWORD cloaked = 0;   // on another virtual desktop, or a suspended app's
    if (SUCCEEDED(::DwmGetWindowAttribute(win, DWMWA_CLOAKED, &cloaked, sizeof cloaked)) && cloaked)
        return false;
    const HMONITOR mon = ::MonitorFromWindow(nw.hwnd, MONITOR_DEFAULTTOPRIMARY);
    if (::MonitorFromWindow(win, MONITOR_DEFAULTTONULL) != mon)
        return false;
    MONITORINFO mi{ sizeof mi };
    RECT        wr{};
    if (!::GetMonitorInfoW(mon, &mi) || !::GetWindowRect(win, &wr))
        return false;
    const bool covers = wr.left <= mi.rcMonitor.left && wr.top <= mi.rcMonitor.top &&
                        wr.right >= mi.rcMonitor.right && wr.bottom >= mi.rcMonitor.bottom;
    if (!covers || !::IsZoomed(win))
        return covers;
    return ::EqualRect(&wr, &mi.rcMonitor) && (!::EqualRect(&mi.rcWork, &mi.rcMonitor) || nw.w->appbar.full_app);
}

// What the window in front says about the bar's monitor: 1 it is there and
// full screen (`front` set to it), 0 it is there and is not, -1 it says
// nothing about it -- none, one of this app's own (a click on a bar), the
// desktop, or a window on another monitor. Windows' own taskbar goes by the
// same: a full-screen app keeps its monitor's taskbar behind it while the
// user works on another monitor. Taken as "not full screen", a click on
// another monitor's bar or window brought this bar back over the app
// (2026-11-29, an app).
int front_full_screen_here(const NativeWin& nw, HWND& front)
{
    front   = nullptr;
    HWND fg = ::GetForegroundWindow();
    if (!fg)
        return -1;
    fg = ::GetAncestor(fg, GA_ROOT);
    DWORD pid = 0;
    ::GetWindowThreadProcessId(fg, &pid);
    if (pid == ::GetCurrentProcessId() || fg == ::GetShellWindow())
        return -1;
    wchar_t cls[32] = {};
    ::GetClassNameW(fg, cls, 32);
    if (wcscmp(cls, L"WorkerW") == 0 || wcscmp(cls, L"Progman") == 0)
        return -1;
    const HMONITOR mon = ::MonitorFromWindow(nw.hwnd, MONITOR_DEFAULTTOPRIMARY);
    if (::MonitorFromWindow(fg, MONITOR_DEFAULTTONULL) != mon)
        return -1;
    if (!full_screen_on_bar_monitor(nw, fg))
        return 0;
    front = fg;
    return 1;
}

// The full-screen watch: while the shell says a full-screen app is up (any
// bar's ab_shell_full), the window in front is looked at again whenever it
// changes or moves -- it may go full screen later (F11 in a browser), or stop
// being, and the shell will not say so twice. Events, not a timer (it was a
// 1 s one): EVENT_SYSTEM_FOREGROUND from every process, and
// EVENT_OBJECT_LOCATIONCHANGE only from the front window's process, hooked
// again on each foreground change -- every other process's moves stay
// unhooked (Wisp's way, ..\wisp\src\dock.rs track_foreground). Out of
// context: delivered by this (the frame) thread's message loop. The look is
// one posted kAppBarFullCheck for all the bars, however many events came.
HWINEVENTHOOK g_full_front_hook = nullptr;   // EVENT_SYSTEM_FOREGROUND
HWINEVENTHOOK g_full_move_hook  = nullptr;   // EVENT_OBJECT_LOCATIONCHANGE, of g_full_move_pid only
DWORD         g_full_move_pid   = 0;
bool          g_full_check_due  = false;     // a kAppBarFullCheck is on its way

// A bar listens while the shell says a full-screen app is up, and while it
// stands aside for one: kept aside after the shell's word went (it may say
// "gone" as the front moves to another monitor), it comes back by the watch
// alone -- the window it stood aside for closed, minimized or out of full
// screen.
bool appbar_listens_full(const NativeWin* nw)
{
    return nw && nw->hwnd && nw->kind == NativeWin::Kind::Window && nw->w && nw->w->is_appbar() &&
           (nw->ab_shell_full || nw->w->appbar.full_app);
}

// The windows the bars stand aside for, watched in their own processes as
// well: with the front on another monitor, such a window leaving full screen
// (a video ended), minimized or closed moves nothing in front. One hook per
// process, for its show, hide, destroy and move events (a minimize moves
// it), each looked at only for those windows.
std::vector<std::pair<DWORD, HWINEVENTHOOK>> g_full_held_hooks;

bool is_held_full_window(HWND hwnd)
{
    for (NativeWin* nw : g_wins)
        if (appbar_listens_full(nw) && nw->ab_full_hwnd == hwnd)
            return true;
    return false;
}

void full_watch_post()
{
    if (g_full_check_due || !g_appbar_msg)
        return;
    for (NativeWin* nw : g_wins)
        if (appbar_listens_full(nw))
        {
            g_full_check_due = ::PostMessageW(nw->hwnd, g_appbar_msg, kAppBarFullCheck, 0) != FALSE;
            return;
        }
}

void CALLBACK full_watch_event(HWINEVENTHOOK, DWORD event, HWND hwnd, LONG obj, LONG child, DWORD, DWORD);

// The moves of the front window's process hooked, none other's.
void full_watch_follow_front()
{
    DWORD pid = 0;
    if (HWND fg = ::GetForegroundWindow())
        ::GetWindowThreadProcessId(fg, &pid);
    if (pid == ::GetCurrentProcessId())
        pid = 0;   // our own windows never count (front_full_screen_here)
    if (pid == g_full_move_pid && (g_full_move_hook != nullptr) == (pid != 0))
        return;
    if (g_full_move_hook)
        ::UnhookWinEvent(g_full_move_hook);
    g_full_move_hook = pid ? ::SetWinEventHook(EVENT_OBJECT_LOCATIONCHANGE, EVENT_OBJECT_LOCATIONCHANGE, nullptr,
                                               &full_watch_event, pid, 0, WINEVENT_OUTOFCONTEXT)
                           : nullptr;
    g_full_move_pid = g_full_move_hook ? pid : 0;
}

void CALLBACK full_watch_event(HWINEVENTHOOK, DWORD event, HWND hwnd, LONG obj, LONG child, DWORD, DWORD)
{
    if (!hwnd || obj != OBJID_WINDOW || child != CHILDID_SELF)
        return;
    if (event == EVENT_SYSTEM_FOREGROUND)
        full_watch_follow_front();
    else
    {
        // A move of the window in front itself, not of another of its app's.
        HWND fg = ::GetForegroundWindow();
        if (!fg || ::GetAncestor(fg, GA_ROOT) != hwnd)
            return;
    }
    full_watch_post();
}

void CALLBACK full_held_event(HWINEVENTHOOK, DWORD, HWND hwnd, LONG obj, LONG child, DWORD, DWORD)
{
    if (hwnd && obj == OBJID_WINDOW && child == CHILDID_SELF && is_held_full_window(hwnd))
        full_watch_post();
}

// The held windows' processes hooked, no others; hooks of processes no bar
// holds a window of any more taken down.
void full_held_update()
{
    std::vector<DWORD> want;
    for (NativeWin* nw : g_wins)
        if (appbar_listens_full(nw) && nw->ab_full_hwnd)
        {
            DWORD pid = 0;
            ::GetWindowThreadProcessId(nw->ab_full_hwnd, &pid);
            if (pid && std::find(want.begin(), want.end(), pid) == want.end())
                want.push_back(pid);
        }
    for (auto it = g_full_held_hooks.begin(); it != g_full_held_hooks.end();)
    {
        if (std::find(want.begin(), want.end(), it->first) != want.end())
        {
            ++it;
            continue;
        }
        ::UnhookWinEvent(it->second);
        it = g_full_held_hooks.erase(it);
    }
    for (DWORD pid : want)
    {
        bool hooked = false;
        for (const auto& h : g_full_held_hooks)
            hooked = hooked || h.first == pid;
        if (hooked)
            continue;
        // EVENT_OBJECT_DESTROY .. EVENT_OBJECT_LOCATIONCHANGE: destroy,
        // show, hide, reorder and the rest of that run, and moves.
        if (HWINEVENTHOOK h = ::SetWinEventHook(EVENT_OBJECT_DESTROY, EVENT_OBJECT_LOCATIONCHANGE, nullptr,
                                                &full_held_event, pid, 0, WINEVENT_OUTOFCONTEXT))
            g_full_held_hooks.emplace_back(pid, h);
        else
            trace_appbar("full-screen watch: no hook on held window's process %lu", pid);
    }
}

// The watch on while any bar listens, off when none does.
void full_watch_update()
{
    full_held_update();
    bool any = false;
    for (NativeWin* nw : g_wins)
        any = any || appbar_listens_full(nw);
    if (any && !g_full_front_hook)
    {
        g_full_front_hook = ::SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, nullptr,
                                              &full_watch_event, 0, 0, WINEVENT_OUTOFCONTEXT);
        trace_appbar("full-screen watch on%s", g_full_front_hook ? "" : ": NO foreground hook");
        full_watch_follow_front();
    }
    else if (!any && g_full_front_hook)
    {
        ::UnhookWinEvent(g_full_front_hook);
        g_full_front_hook = nullptr;
        if (g_full_move_hook)
            ::UnhookWinEvent(g_full_move_hook);
        g_full_move_hook = nullptr;
        g_full_move_pid  = 0;
        trace_appbar("full-screen watch off");
    }
}

// The bar out of the way while a full-screen app is up on its monitor and it
// is to step aside for one (hideForFullScreen), back otherwise: from the
// full-screen check below, and as hideForFullScreen changes while one is up
// (an app turns it off while its apps menu is open on the bar's monitor, so
// the bar comes with the menu, and on again as the menu closes). Only a bar
// hidden here is shown here: one its .dil hid stays hidden.
void appbar_apply_hold(NativeWin& nw)
{
    const dil::WindowState::AppBar& ab = nw.w->appbar;
    if (ab.full_app && ab.hide_for_full)
    {
        if (!nw.ab_hidden && ::IsWindowVisible(nw.hwnd))
        {
            trace_appbar("bar %p: hidden for the full-screen app", (void*)nw.hwnd);
            ::ShowWindow(nw.hwnd, SW_HIDE);
            nw.ab_hidden = true;
        }
    }
    else if (nw.ab_hidden)
    {
        trace_appbar("bar %p: shown%s", (void*)nw.hwnd, ab.full_app ? " over the full-screen app" : "");
        // Above the full-screen app (it may be topmost too, and in front of
        // the bar's old place), never taking focus from what is in front.
        ::SetWindowPos(nw.hwnd, HWND_TOPMOST, 0, 0, 0, 0,
                       SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
        nw.ab_hidden = false;
    }
}

// The bar hidden or shown for a full-screen app: the shell's word, checked
// against the window in front -- and again as the front window changes or
// moves, while the shell's word stands (the full-screen watch above).
// With the front saying nothing of this bar's monitor (front_full_screen_here
// -1: another monitor's, ours, the desktop) the bar stays as it is while the
// window it stands aside for still is full screen there.
void appbar_apply_full(NativeWin& nw)
{
    dil::WindowState::AppBar& ab = nw.w->appbar;
    HWND       front = nullptr;
    const int  here  = front_full_screen_here(nw, front);
    bool       full  = false;
    if (here >= 0)
    {
        full            = nw.ab_shell_full && here == 1;
        nw.ab_full_hwnd = full ? front : nullptr;
    }
    else
    {
        full = ab.full_app && full_screen_on_bar_monitor(nw, nw.ab_full_hwnd);
        if (!full)
            nw.ab_full_hwnd = nullptr;
    }
    const bool changed = full != ab.full_app;
    ab.full_app        = full;   // before the watch: whether this bar listens follows it
    full_watch_update();
    if (!changed)
        return;
    trace_appbar("bar %p: full-screen app %s", (void*)nw.hwnd, full ? "up" : "gone");
    appbar_apply_hold(nw);
    appbar_tell(nw);
}

void appbar_callback(NativeWin& nw, WPARAM code, LPARAM lp)
{
    if (!nw.w || !nw.w->is_appbar())
        return;
    if (code != kAppBarRedock && code != kAppBarFullCheck)
        trace_appbar("bar %p: ABN %u (lp %p)", (void*)nw.hwnd, (unsigned)code, (void*)lp);
    switch (code)
    {
    case kAppBarFullCheck:
        // The full-screen watch's look: one for every bar that listens.
        g_full_check_due = false;
        for (NativeWin* other : g_wins)
            if (appbar_listens_full(other))
                appbar_apply_full(*other);
        break;
    case ABN_POSCHANGED:
        appbar_dock(nw);
        break;
    case kAppBarRedock:
        appbar_dock(nw, true);
        break;
    case ABN_FULLSCREENAPP:
        nw.ab_shell_full = lp != 0;
        appbar_apply_full(nw);
        break;
    default:
        break;
    }
}

void set_full(NativeWin& nw, bool on)
{
    if (!nw.hwnd || on == nw.full)
        return;
    if (on)
    {
        nw.placement.length = sizeof nw.placement;
        ::GetWindowPlacement(nw.hwnd, &nw.placement);
        MONITORINFO mi{ sizeof mi };
        ::GetMonitorInfoW(::MonitorFromWindow(nw.hwnd, MONITOR_DEFAULTTONEAREST), &mi);
        const LONG_PTR style = ::GetWindowLongPtrW(nw.hwnd, GWL_STYLE);
        ::SetWindowLongPtrW(nw.hwnd, GWL_STYLE, (style & ~(LONG_PTR)WS_OVERLAPPEDWINDOW) | WS_POPUP);
        ::SetWindowPos(nw.hwnd, HWND_TOP, mi.rcMonitor.left, mi.rcMonitor.top,
                       mi.rcMonitor.right - mi.rcMonitor.left, mi.rcMonitor.bottom - mi.rcMonitor.top,
                       SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
    }
    else
    {
        DWORD style = 0, ex = 0;
        styles_for(nw.w ? nw.w->flags : 1, style, ex);
        ::SetWindowLongPtrW(nw.hwnd, GWL_STYLE, (LONG_PTR)style | (::IsWindowVisible(nw.hwnd) ? WS_VISIBLE : 0));
        ::SetWindowPlacement(nw.hwnd, &nw.placement);
        ::SetWindowPos(nw.hwnd, nullptr, 0, 0, 0, 0,
                       SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
    }
    nw.full  = on;
    nw.stale = true;
}

// A Window's visibility, as its .dil or a show call asked.
void apply_visibility(NativeWin& nw, int vis)
{
    if (!nw.hwnd)
        return;
    if (vis == 5)
    {
        set_full(nw, true);
        ::ShowWindow(nw.hwnd, SW_SHOW);
        return;
    }
    set_full(nw, false);
    ::ShowWindow(nw.hwnd, vis == 4 ? SW_SHOWMAXIMIZED : vis == 3 ? SW_SHOWMINIMIZED : vis == 0 ? SW_HIDE : SW_SHOWNORMAL);
}

// Modality, as dil::windows::blocked_by() says it: a WindowModal Window
// blocks the windows it belongs to, an ApplicationModal one every other window
// of the app but its own. Disabled here, enabled again when it goes.
// How many modal Windows hold each window disabled: the first disables it, the
// last to go enables it again -- two modal ones over the same window, closed in
// either order. One something else disabled (a system dialog) is left to it.
std::vector<std::pair<HWND, int>> g_held;

void hold_disabled(NativeWin& modal, HWND h)
{
    for (auto& e : g_held)
        if (e.first == h)
        {
            ++e.second;
            modal.disabled.push_back(h);
            return;
        }
    if (!::IsWindowEnabled(h))
        return;
    ::EnableWindow(h, FALSE);
    g_held.push_back({ h, 1 });
    modal.disabled.push_back(h);
}

void block_for(NativeWin& nw)
{
    if (!nw.w || nw.w->modality == 0)
        return;
    for (const dil::WindowState* b : dil::windows::blocked_by(*nw.w))
        if (const HWND h = hwnd_for_state(b))
            if (h != nw.hwnd)
                hold_disabled(nw, h);
}

void unblock_for(NativeWin& nw)
{
    for (HWND h : nw.disabled)
        for (size_t i = 0; i < g_held.size(); ++i)
            if (g_held[i].first == h)
            {
                if (--g_held[i].second <= 0)
                {
                    g_held.erase(g_held.begin() + (std::ptrdiff_t)i);
                    if (::IsWindow(h))
                        ::EnableWindow(h, TRUE);
                }
                break;
            }
    nw.disabled.clear();
}

// A Window shown while a modal one is up that blocks it: disabled too, from
// the start, held by the one that blocks it (dil::windows::blocker() -- not
// an older modal one, which a modal Window shown over it is not blocked by).
void block_new(NativeWin& nw)
{
    if (!nw.w || !nw.hwnd)
        return;
    const dil::WindowState* b = dil::windows::blocker(*nw.w);
    if (!b)
        return;
    if (NativeWin* m = win_for(*b))
        if (m != &nw && m->hwnd)
            hold_disabled(*m, nw.hwnd);
}

// A window gone that a modal one held disabled (taken down with its owner):
// off the counts, so a later window given the same handle is not taken for it.
void forget_held(HWND h)
{
    for (size_t i = 0; i < g_held.size(); ++i)
        if (g_held[i].first == h)
        {
            g_held.erase(g_held.begin() + (std::ptrdiff_t)i);
            break;
        }
    for (NativeWin* m : g_wins)
        m->disabled.erase(std::remove(m->disabled.begin(), m->disabled.end(), h), m->disabled.end());
}

// The window going, from here (its Window closed, its popup shut): what its
// modality blocked works again first, so activation goes back to its owner.
void destroy_native(NativeWin& nw)
{
    unblock_for(nw);   // also when its owner going took its window already
    if (!nw.hwnd)
        return;
    forget_cursor(nw.hwnd);
    modal_frames_stop(nw.hwnd, kSizingFrameTimer);
    nw.sizing = nw.menu_loop = false;
    if (g_backend.closing && nw.backend)
        g_backend.closing(nw);
    const HWND h = nw.hwnd;
    if (nw.dc)
        ::ReleaseDC(h, nw.dc);
    if (nw.kind == NativeWin::Kind::Window)
    {
        uia::detach(h);
        remove_drop_target(h);
        appbar_remove(nw);   // an AppBarWindow's strip goes back to the desktop
        nw.ab_applied    = false;
        nw.ab_hidden     = false;
        nw.ab_shell_full = false;
        nw.ab_full_hwnd  = nullptr;
        // Its auto-hide and its backdrop went with the window (its timers
        // and its region are the window's): a new one starts in sight.
        nw.ah_on = nw.ah_clipped = nw.ah_waiting = nw.ah_sliding = nw.ah_drag = false;
        nw.ah_part = nw.ah_from = nw.ah_to = 1.0f;
        nw.ab_backdrop = -1;
        nw.see_through = false;
        if (nw.w)
            nw.w->appbar.shown_part = 1.0f;
        if (nw.w)
            nw.w->appbar.full_app = false;
        full_watch_update();   // the last bar listening gone: the watch off
    }
    // Off the list first: its WM_DESTROY finds nothing left to do.
    nw.hwnd     = nullptr;
    nw.dc       = nullptr;
    nw.shown    = false;
    nw.full     = false;
    nw.tracking = false;
    nw.hovering = false;
    nw.in.changes.clear();
    if (nw.held)
    {
        dil::input::cancel(now_seconds(), nw.session);
        nw.held = 0;
    }
    // Its touches too: their ends will not come to a window that is gone, and
    // its session is deleted after this.
    touch_reset(now_seconds(), nw.session);
    ::DestroyWindow(h);
    // Its WM_DESTROY found nothing (off the list above), so what forget_held()
    // does there is done here: a modal Window holding this one disabled
    // otherwise kept its handle, and a later window given the same handle was
    // taken for it (left enabled under the modal one, or enabled when it went).
    forget_held(h);
    if (g_log_name && nw.w)
        printf("%s: Window \"%s\" closed\n", g_log_name, nw.w->title.c_str());
}

LRESULT WINAPI win_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    NativeWin* nw = win_for(hwnd);
    if (!nw)
        return ::DefWindowProcW(hwnd, msg, wp, lp);
    const bool popup = nw->kind == NativeWin::Kind::Popup;
    // An independent Window's taskbar button, made (again): its progress bar
    // is put back (dil::taskbar_progress).
    if (!popup && taskbar_button_message(hwnd, msg))
        return 0;
    // A Window's tree, asked for by Narrator or Inspect.
    if (msg == WM_GETOBJECT && !popup)
    {
        bool          handled = false;
        const LRESULT r       = uia::on_getobject(hwnd, wp, lp, handled);
        if (handled)
            return r;
    }

    switch (msg)
    {
    // A tooltip lets the pointer through to what it describes.
    // So does the see-through room round a popup, left for its shadow: a
    // press there lands on the window under it, which closes the popup as a
    // press beside it would.
    case WM_NCHITTEST:
        if (popup && nw->popup && nw->popup->passive)
            return HTTRANSPARENT;
        if (popup && nw->popup)
        {
            POINT pt{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
            ::ScreenToClient(hwnd, &pt);
            const float     d = nw->popup->window_pad();
            const dil::Rect f = nw->popup->frame();
            if ((float)pt.x < d || (float)pt.y < d || (float)pt.x >= d + f.w || (float)pt.y >= d + f.h)
                return HTTRANSPARENT;
        }
        break;

    // A popup never takes activation: its keys go on arriving in the window
    // it was opened from, as a native menu's do. Nor does an AppBarWindow,
    // unless it says it takes focus: a click on a taskbar leaves the app the
    // user is in active, as Explorer's does.
    case WM_MOUSEACTIVATE:
        if (popup || (nw->w && nw->w->is_appbar() && !nw->w->appbar.takes_focus))
            return MA_NOACTIVATE;
        break;
    case WM_POINTERACTIVATE:
        if (popup || (nw->w && nw->w->is_appbar() && !nw->w->appbar.takes_focus))
            return PA_NOACTIVATE;
        break;
    }

    // AppBarWindow: the shell's ABN_* notices and our own re-dock, and what the
    // AppBar documentation asks a bar to pass on.
    if (!popup && nw->w && nw->w->is_appbar())
    {
        // Explorer started again (it crashed, or was restarted): the new one
        // knows none of the bars the old one had. A bar still counting itself
        // registered sent it ABM_SETPOS for an appbar it never saw, and each
        // work-area change that followed docked it again, round and round
        // (an app: Windows' bar and the work area flipping every ~60 ms).
        // Forgotten, and docked afresh: ABM_NEW to the new Explorer.
        static const UINT taskbar_created = ::RegisterWindowMessageW(L"TaskbarCreated");
        if (taskbar_created && msg == taskbar_created)
        {
            // Registered with this Explorer already (redock_appbars_with_new_shell
            // came first, or the same Explorer sends it again -- a late shell
            // extension asking icons again): nothing to do. Removing and
            // adding it again would flick the work area once more.
            const bool stale = !nw->ab_registered || appbar_stale(*nw);
            trace_appbar("bar %p: TaskbarCreated (registered %d, %s)", (void*)hwnd, nw->ab_registered ? 1 : 0,
                         stale ? "docking afresh" : "with this Explorer already");
            if (stale)
            {
                appbar_remove(*nw);
                if (nw->w->docked() && g_appbar_msg)
                    ::PostMessageW(hwnd, g_appbar_msg, kAppBarRedock, 0);
            }
            return 0;
        }
        if (g_appbar_msg && msg == g_appbar_msg)
        {
            appbar_callback(*nw, wp, lp);
            return 0;
        }
        switch (msg)
        {
        case WM_ACTIVATE:
            if (nw->ab_registered)
            {
                APPBARDATA abd{ sizeof abd };
                abd.hWnd = hwnd;
                ::SHAppBarMessage(ABM_ACTIVATE, &abd);
            }
            break;
        case WM_WINDOWPOSCHANGED:
            if (nw->ab_registered)
            {
                APPBARDATA abd{ sizeof abd };
                abd.hWnd = hwnd;
                ::SHAppBarMessage(ABM_WINDOWPOSCHANGED, &abd);
            }
            // Moved to another monitor (its `screen` set, a monitor gone): dock there.
            if (nw->ab_applied && nw->w->docked() &&
                ::MonitorFromWindow(hwnd, MONITOR_DEFAULTTOPRIMARY) != nw->ab_monitor)
                ::PostMessageW(hwnd, g_appbar_msg ? g_appbar_msg : WM_NULL, kAppBarRedock, 0);
            break;
        case WM_DISPLAYCHANGE:
        case WM_SETTINGCHANGE:
            // A monitor's size or the work area changed: dock again once it has
            // settled. (Our own work-area fix sends no WM_SETTINGCHANGE.)
            if (nw->w->docked() && g_appbar_msg && (msg == WM_DISPLAYCHANGE || wp == SPI_SETWORKAREA))
            {
                if (trace_appbar_on())
                {
                    MONITORINFO mi{ sizeof mi };
                    ::GetMonitorInfoW(::MonitorFromWindow(hwnd, MONITOR_DEFAULTTOPRIMARY), &mi);
                    trace_appbar("bar %p: %s, work area now (%ld,%ld)-(%ld,%ld): dock again", (void*)hwnd,
                                 msg == WM_DISPLAYCHANGE ? "WM_DISPLAYCHANGE" : "SPI_SETWORKAREA", mi.rcWork.left,
                                 mi.rcWork.top, mi.rcWork.right, mi.rcWork.bottom);
                }
                ::PostMessageW(hwnd, g_appbar_msg, kAppBarRedock, 0);
            }
            break;
        }
    }

    if (pointer_message(hwnd, msg, wp, lp, nw->in))
    {
        if (msg == WM_MOUSEMOVE && !nw->tracking)
        {
            TRACKMOUSEEVENT t{ sizeof t, TME_LEAVE, hwnd, 0 };
            nw->tracking = ::TrackMouseEvent(&t) != FALSE;
        }
        dirty();
        return 0;
    }

    if (touch_message(hwnd, msg, wp, lp, now_seconds(), nullptr, nw->session))
    {
        dirty();
        return 0;
    }

    if (!popup)
    {
        LRESULT r = 0;
        if (ime_message(hwnd, msg, wp, lp, r))
        {
            dirty();
            return r;
        }
        if (msg == WM_IME_SETCONTEXT)
            return ::DefWindowProcW(hwnd, msg, wp, lp & ~(LPARAM)ISC_SHOWUICOMPOSITIONWINDOW);
    }

    switch (msg)
    {
    case WM_SETCURSOR:
        if (cursor_message(hwnd, lp))
            return TRUE;
        break;
    case WM_MOUSELEAVE:
        trace_leave("WM_MOUSELEAVE hwnd %p hovering %d", (void*)hwnd, nw->hovering ? 1 : 0);
        nw->tracking = false;
        nw->left     = true;   // told in its next frame, after its moves
        dirty();
        return 0;

    case WM_XBUTTONDOWN:
    case WM_XBUTTONUP:
        if (!popup && back_button_message(msg, wp, now_seconds(), nw->session))
        {
            dirty();
            return TRUE;
        }
        break;

    case WM_CHAR:
        if (popup)
            break;
        char_message(msg, wp, now_seconds(), nw->session);
        dirty();
        return 0;

    case WM_KEYDOWN:
    case WM_SYSKEYDOWN:
    case WM_KEYUP:
    case WM_SYSKEYUP:
    {
        if (popup)
            break;
        KeyOptions opt;
        opt.back_keys = true;
        key_message(hwnd, msg, wp, lp, now_seconds(), opt, nullptr, nw->session);
        dirty();
        // Alt+F4 and the system menu still reach DefWindowProc.
        if (msg == WM_SYSKEYDOWN && (wp == VK_F4 || wp == VK_SPACE))
            break;
        return 0;
    }

    case WM_SYSCOMMAND:
        if ((wp & 0xFFF0) == SC_KEYMENU)   // no ALT menu
            return 0;
        break;

    case WM_GETMINMAXINFO:
        // A Window's minimumWidth/Height and maximumWidth/Height (dp) at its
        // own scale, plus the frame -- as the app's window takes
        // ApplicationWindow's (dil_app_win32.cpp).
        if (!popup && nw->w)
        {
            MINMAXINFO*             mm = (MINMAXINFO*)lp;
            const dil::WindowState& w  = *nw->w;
            const float             s  = window_scale(*nw);
            const DWORD             style = (DWORD)::GetWindowLongPtrW(hwnd, GWL_STYLE);
            const DWORD             ex    = (DWORD)::GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
            if (w.min_width > 0 || w.min_height > 0)
            {
                RECT r = { 0, 0, (LONG)((float)(std::max)(1, w.min_width) * s + 0.5f),
                           (LONG)((float)(std::max)(1, w.min_height) * s + 0.5f) };
                ::AdjustWindowRectEx(&r, style, FALSE, ex);
                if (w.min_width > 0)
                    mm->ptMinTrackSize.x = r.right - r.left;
                if (w.min_height > 0)
                    mm->ptMinTrackSize.y = r.bottom - r.top;
            }
            if (w.max_width > 0 || w.max_height > 0)
            {
                RECT r = { 0, 0, (LONG)((float)(std::max)(1, w.max_width) * s + 0.5f),
                           (LONG)((float)(std::max)(1, w.max_height) * s + 0.5f) };
                ::AdjustWindowRectEx(&r, style, FALSE, ex);
                if (w.max_width > 0)
                    mm->ptMaxTrackSize.x = r.right - r.left;
                if (w.max_height > 0)
                    mm->ptMaxTrackSize.y = r.bottom - r.top;
            }
            return 0;
        }
        break;

    case WM_SIZE:
        if (wp != SIZE_MINIMIZED)
        {
            const int w = LOWORD(lp), h = HIWORD(lp);
            if (w != nw->fb_w || h != nw->fb_h)
            {
                nw->fb_w = w;
                nw->fb_h = h;
                if (g_backend.resized && nw->backend)
                    g_backend.resized(*nw);
            }
            nw->stale = true;
        }
        report(*nw);
        dirty();
        // Inside the border-drag loop nothing else runs: drawn now, or what
        // the window grew by would stay black until the button is let go.
        if (nw->sizing && wp != SIZE_MINIMIZED && g_backend.modal_frame)
            g_backend.modal_frame(true);
        return 0;

    case WM_ENTERSIZEMOVE:
        // Windows' own loop runs until the drag ends, instead of the host's: a
        // timer it dispatches keeps the frames coming (animations, what a
        // resize needs a frame more to settle, a worker's post).
        nw->sizing = true;
        dismiss_popup_windows();
        modal_frames_start(hwnd, kSizingFrameTimer);
        return 0;

    case WM_EXITSIZEMOVE:
        modal_frames_stop(hwnd, kSizingFrameTimer);
        nw->sizing = false;
        dirty();
        return 0;

    // Its system menu: another loop of Windows', with the same timer.
    case WM_ENTERMENULOOP:
        nw->menu_loop = true;
        modal_frames_start(hwnd, kSizingFrameTimer);
        break;
    case WM_EXITMENULOOP:
        nw->menu_loop = false;
        if (!nw->sizing)
            modal_frames_stop(hwnd, kSizingFrameTimer);
        dirty();
        break;

    case WM_TIMER:
        if (wp == kSizingFrameTimer)
        {
            // Started by a press on its frame that no loop followed (or whose
            // loop is over): done once nothing is held any more.
            if (!nw->sizing && !nw->menu_loop && mouse_buttons_up())
            {
                modal_frames_stop(hwnd, kSizingFrameTimer);
                return 0;
            }
            if (g_backend.modal_frame)
                g_backend.modal_frame(false);
            return 0;
        }
        // An auto-hide bar's wait before it goes.
        if (!popup && wp == kAutoHideWaitTimer)
        {
            autohide_timer(*nw, (UINT_PTR)wp);
            return 0;
        }
        break;

    case WM_MOVE:
        report(*nw);
        screens_check(false);   // on another monitor now?
        return 0;

    case WM_DPICHANGED:
    {
        nw->dpi = HIWORD(wp);
        const RECT* r = (const RECT*)lp;
        ::SetWindowPos(hwnd, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top,
                       SWP_NOZORDER | SWP_NOACTIVATE);
        // A docked bar's strip is its thickness at the new scale, not the
        // rectangle Windows suggests: docked again once this has settled.
        if (nw->w && nw->w->docked() && g_appbar_msg)
            ::PostMessageW(hwnd, g_appbar_msg, kAppBarRedock, 0);
        nw->stale = true;
        dirty();
        return 0;
    }

    case WM_ACTIVATE:
        if (!popup)
            activate_window(wp, lp, nw->w);
        dirty();
        break;

    case WM_KILLFOCUS:
        // A release that would go to another window: let go of what is held.
        if (nw->held)
        {
            dil::input::cancel(now_seconds(), nw->session);
            nw->held = 0;
        }
        touch_reset(now_seconds(), nw->session);
        dirty();
        break;

    // A press on its frame, not on anything DIL draws: what is open over the
    // app closes, as a native menu does.
    case WM_NCLBUTTONDOWN:
    case WM_NCRBUTTONDOWN:
        dismiss_popup_windows();
        dirty();
        // Windows holds the thread from here until it knows what the press is
        // (a drag, a click on a title bar's button): frames by the timer
        // meanwhile, where that loop dispatches it. Its handler stops it.
        if (!popup)
            modal_frames_start(hwnd, kSizingFrameTimer);
        break;

    case WM_ERASEBKGND:
        return 1;   // the frame paints every pixel

    case WM_PAINT:
    {
        PAINTSTRUCT ps;
        ::BeginPaint(hwnd, &ps);
        ::EndPaint(hwnd, &ps);
        nw->stale = true;
        dirty();
        return 0;
    }

    // The close button asks the Window, whose onClosing may keep it up; it
    // is the Window going down that takes this window away (win_close()).
    case WM_CLOSE:
        if (!popup && nw->w && nw->w->close_request)
            nw->w->close_request(nw->w->ctx);
        dirty();
        return 0;

    // Taken down by its owner going -- the app closing -- rather than from
    // here: nothing is left to draw into.
    case WM_DESTROY:
        // What its modality blocked works again: a modal Window taken down
        // with the window it belongs to. And it is held by none.
        unblock_for(*nw);
        forget_held(hwnd);
        modal_frames_stop(hwnd, kSizingFrameTimer);
        nw->sizing = nw->menu_loop = false;
        if (!popup)
        {
            uia::detach(hwnd);
            // As destroy_native() does: OLE's registration otherwise keeps the
            // drop target, and the Window it points at, for good.
            remove_drop_target(hwnd);
            // ...and an AppBarWindow's strip goes back to the desktop: taken
            // down with the app's window (quit), it never passes destroy_native(),
            // and the shell kept the space reserved for a bar that was gone.
            appbar_remove(*nw);
            nw->ab_applied = false;
            nw->ab_hidden  = false;
        }
        // What it held is let go, mouse and touch: their ends will not come.
        if (nw->held)
        {
            dil::input::cancel(now_seconds(), nw->session);
            nw->held = 0;
        }
        touch_reset(now_seconds(), nw->session);
        nw->in.changes.clear();
        if (g_backend.closing && nw->backend)
            g_backend.closing(*nw);
        nw->hwnd  = nullptr;
        nw->dc    = nullptr;
        nw->shown = false;
        return 0;
    }
    return ::DefWindowProcW(hwnd, msg, wp, lp);
}

void register_class()
{
    if (g_registered)
        return;
    WNDCLASSEXW wc{ sizeof wc };
    wc.style         = CS_OWNDC;
    wc.lpfnWndProc   = win_proc;
    wc.hInstance     = ::GetModuleHandleW(nullptr);
    wc.hCursor       = ::LoadCursorA(nullptr, IDC_ARROW);
    wc.lpszClassName = g_class;
    // The app's own icon, where a caption shows one.
    wc.hIcon   = (HICON)::LoadImageW(wc.hInstance, MAKEINTRESOURCEW(1), IMAGE_ICON, 0, 0, LR_DEFAULTSIZE | LR_SHARED);
    wc.hIconSm = wc.hIcon;
    ::RegisterClassExW(&wc);
    g_registered = true;
}

// A window's title bar (and frame) in the dark variant, or back: DWMWA_USE_IMMERSIVE_DARK_MODE,
// 20 from Windows 10 20H1 and 19 before it. Looked up, not linked, so the hosts that build
// this file without dil_win32_theme.cpp need nothing more.
bool g_titles_dark = false;

void dark_title_bar(HWND h, bool dark)
{
    using SetAttr = HRESULT(WINAPI*)(HWND, DWORD, LPCVOID, DWORD);
    static SetAttr set = []() -> SetAttr {
        HMODULE dwm = ::LoadLibraryW(L"dwmapi.dll");
        return dwm ? (SetAttr)::GetProcAddress(dwm, "DwmSetWindowAttribute") : nullptr;
    }();
    if (!set || !h)
        return;
    const BOOL on = dark ? TRUE : FALSE;
    if (FAILED(set(h, 20, &on, sizeof on)))
        set(h, 19, &on, sizeof on);
}

// The window was made: what every one needs before its first frame.
void made(NativeWin& nw)
{
    nw.dc  = ::GetDC(nw.hwnd);
    nw.dpi = dpi_for_window(nw.hwnd);
    RECT rc{};
    ::GetClientRect(nw.hwnd, &rc);
    nw.fb_w  = rc.right - rc.left;
    nw.fb_h  = rc.bottom - rc.top;
    nw.stale = true;
    nw.shown = false;
    nw.in.all_buttons = true;
    // No input method until an editor in it takes focus.
    ::ImmAssociateContextEx(nw.hwnd, nullptr, 0);
    // A Window's caption in the app's variant, light or dark -- only the app's
    // own window had it, and a dark app opened light title bars.
    if (nw.kind == NativeWin::Kind::Window)
        dark_title_bar(nw.hwnd, g_titles_dark);
    // Drags from other apps, and ours, onto its DropAreas.
    if (nw.kind == NativeWin::Kind::Window)
        install_drop_target(nw.hwnd, nw.w);
    if (g_backend.created)
        g_backend.created(nw);
}

void create_window_for(NativeWin& nw)
{
    register_class();
    dil::WindowState& w = *nw.w;
    DWORD style = 0, ex = 0;
    styles_for(w.flags, style, ex);
    // An AppBarWindow: a borderless tool window over everything, which no click
    // activates unless it takes focus -- whatever its flags say (Frameless|Tool
    // otherwise lost the tool window: styles_for() reads Frameless first).
    if (w.is_appbar())
    {
        style = WS_POPUP;
        ex    = WS_EX_TOOLWINDOW | WS_EX_TOPMOST | (w.appbar.takes_focus ? 0 : WS_EX_NOACTIVATE);
        if (!g_appbar_msg)
            g_appbar_msg = ::RegisterWindowMessageW(L"DilAppBarCallback");
        // See-through: a surface whose alpha the desktop shows through, as a
        // popup's (the backend makes it so: WindowBackend::created reads
        // nw.see_through). The style is the window's for good, which is why
        // AppBarWindow makes its window anew when seeThrough changes.
        nw.see_through = w.appbar.see_through;
        if (nw.see_through)
            ex |= g_backend.popup_ex_style;
    }
    else
        nw.see_through = false;
    const HWND owner = owner_hwnd(w);
    // Owned by none: a taskbar button of its own, which a tool window lacks.
    if (w.independent && !(ex & WS_EX_TOOLWINDOW))
        ex |= WS_EX_APPWINDOW;
    // Its size at the scale of the monitor it opens on: the owner's, to begin
    // with; a Window placed on another is sized again once it is there.
    const float s  = dil::desktop::scale();
    const int   cw = (int)((float)(w.width > 0 ? w.width : 640) * s + 0.5f);
    const int   ch = (int)((float)(w.height > 0 ? w.height : 480) * s + 0.5f);
    RECT r{ 0, 0, cw, ch };
    ::AdjustWindowRectEx(&r, style, FALSE, ex);
    const int ow = r.right - r.left, oh = r.bottom - r.top;
    int x = 0, y = 0;
    bool placed = w.placed;
    if (placed)
    {
        x = (int)lroundf((float)w.x * s) + r.left;
        y = (int)lroundf((float)w.y * s) + r.top;
        // Put back where an earlier run left it (rememberAs) on a monitor
        // that is gone, or with less of its title bar than can be dragged on
        // a monitor's work area (48 by 24 px): centred instead.
        RECT probe{ x, y, x + ow, y + 48 };
        MONITORINFO mi{ sizeof mi };
        RECT on{};
        if (!::GetMonitorInfoW(::MonitorFromRect(&probe, MONITOR_DEFAULTTONEAREST), &mi) ||
            !::IntersectRect(&on, &probe, &mi.rcWork) || on.right - on.left < 48 || on.bottom - on.top < 24)
            placed = false;
    }
    if (!placed)
        centre_over_owner(owner, ow, oh, x, y);

    nw.hwnd = ::CreateWindowExW(ex, g_class, widen(w.title).c_str(), style, x, y, ow, oh, owner, nullptr,
                                ::GetModuleHandleW(nullptr), nullptr);
    if (!nw.hwnd)
    {
        if (g_log_name)
            printf("%s: cannot create the Window \"%s\"\n", g_log_name, w.title.c_str());
        return;
    }
    // A UI Automation root of its own: Narrator reads what the Window shows.
    uia::attach(nw.hwnd, widen(w.title).c_str());
    made(nw);
    // On a monitor of another scale than the one it was sized for.
    const float real = window_scale(nw);
    if (fabsf(real - s) > 0.001f)
    {
        place_client(nw.hwnd, false, 0, 0, true, (int)((float)(w.width > 0 ? w.width : 640) * real + 0.5f),
                     (int)((float)(w.height > 0 ? w.height : 480) * real + 0.5f));
        RECT rc{};
        ::GetClientRect(nw.hwnd, &rc);
        nw.fb_w = rc.right;
        nw.fb_h = rc.bottom;
        if (g_backend.resized && nw.backend)
            g_backend.resized(nw);
    }
    // What its .dil says its size is, to tell a later write of it from the
    // size the user left it at.
    nw.declared_w = (float)(w.width > 0 ? w.width : 640);
    nw.declared_h = (float)(w.height > 0 ? w.height : 480);
    if (const dil::Item* rt = w.root)
    {
        const float main = dil::desktop::scale() > 0.0f ? dil::desktop::scale() : 1.0f;
        if (rt->w_mode == dil::SizeMode::Affine && rt->w_frac == 0.0f && rt->w_off > 0.0f)
            nw.declared_w = rt->w_off / main;
        if (rt->h_mode == dil::SizeMode::Affine && rt->h_frac == 0.0f && rt->h_off > 0.0f)
            nw.declared_h = rt->h_off / main;
    }
    // Made at the size it asked for: brought into its limits, if it has any,
    // before its first frame.
    nw.pending    = (w.min_width | w.min_height | w.max_width | w.max_height) ? kWantLimits : 0;
    // A docked AppBarWindow: on its edge before its first frame. (Its `screen`,
    // if another, moves it after this; WM_WINDOWPOSCHANGED docks it there.)
    if (w.docked())
    {
        nw.pending = 0;   // the dock owns its size
        appbar_dock(nw, true);
    }
    block_for(nw);
    block_new(nw);
    report(nw);
    if (g_log_name)
        printf("%s: Window \"%s\" opened, %dx%d dp\n", g_log_name, w.title.c_str(), w.width, w.height);
}

dil::input::Session* win_open(dil::WindowState& w)
{
    NativeWin* nw = win_for(w);
    if (!nw)
    {
        nw          = new NativeWin();
        nw->kind    = NativeWin::Kind::Window;
        nw->w       = &w;
        nw->session = dil::input::new_session();
        g_wins.push_back(nw);
    }
    if (!nw->hwnd)
        create_window_for(*nw);
    dirty();
    return nw->session;
}

void win_close(dil::WindowState& w)
{
    NativeWin* nw = win_for(w);
    if (!nw)
        return;
    destroy_native(*nw);
    dirty();
}

// A .dil moving, sizing, renaming or raising a Window: its window follows,
// before its next frame -- not now, which may be inside one.
void win_changed(dil::WindowState& w, char what)
{
    NativeWin* nw = win_for(w);
    if (!nw || !nw->hwnd)
        return;
    switch (what)
    {
    case 't':
        ::SetWindowTextW(nw->hwnd, widen(w.title).c_str());
        uia::attach(nw->hwnd, widen(w.title).c_str());
        return;
    case 'x': nw->pending |= kWantX; break;
    case 'y': nw->pending |= kWantY; break;
    case 'w': nw->pending |= kWantW; trace_appbar("window %p: width %d asked", (void*)nw->hwnd, w.width); break;
    case 'h': nw->pending |= kWantH; break;
    case 'V': nw->pending |= kWantVis; break;
    case 'r': nw->pending |= kWantRaise; break;
    case 'a': nw->pending |= kWantFocus; break;
    case 'l': nw->pending |= kWantLower; break;
    case 'm': case 'n': case 'M': case 'N': nw->pending |= kWantLimits; break;
    case 'B': nw->pending |= kWantDock; break;   // an AppBarWindow's dock changed
    case 'F': nw->pending |= kWantHold; break;   // ...its hideForFullScreen alone
    case 'H': nw->pending |= kWantKeep; break;   // ...its autoHideHold alone
    default:  return;
    }
    dirty();
}

// The Window's state is going: its record goes with it -- the window itself
// already did, in win_close() when it was up -- once no frame is walking the
// list (reap_native_windows(), which also lets go of its input session).
// Left, it pointed at the freed state for good, and a Window made at that
// address later was taken for its owner.
void win_forget(dil::WindowState& w)
{
    NativeWin* nw = win_for(w);
    if (!nw)
        return;
    destroy_native(*nw);
    nw->w    = nullptr;
    nw->dead = true;
}

// Whether its tree is this host's, not the runtime's: up, with a frame
// buffer -- as lay_out_other_windows() (dil_app_win32.cpp) and draw_windows()
// lay one out -- or minimized, which neither lays out and the runtime must
// not either: its tree keeps the size it had, as a minimized
// window's geometry (laid out at its WindowState size, a maximized window
// minimized changed size, and every size handler in it ran for a size never
// seen; review 2026-11-30). The runtime lays out the rest: hidden, or made
// and not drawn yet (dil::lay_out_window()).
bool win_lays_out(const dil::WindowState& w)
{
    const NativeWin* nw = win_for(w);
    if (!w.visible || !nw || nw->dead || !nw->hwnd)
        return false;
    return ::IsIconic(nw->hwnd) || (nw->fb_w > 0 && nw->fb_h > 0);
}

// Its monitor's scale, as it is shown: the window's own once it has one
// (kept while it is hidden); 0 before -- the frame's, the app's monitor,
// where it opens (a remembered place on another monitor is corrected by its
// first frame).
float win_scale_for(const dil::WindowState& w)
{
    const NativeWin* nw = win_for(w);
    return nw && nw->hwnd && nw->dpi > 0 ? window_scale(*nw) : 0.0f;
}

const dil::WindowHost kWindowHost = { &win_open, &win_close, &win_forget, &win_lays_out, &win_scale_for };

//-----------------------------------------------------------------------------
// Popups
//-----------------------------------------------------------------------------

// A press outside the app's windows while a popup is open: a menu-like popup
// goes, as a native menu does. Losing the foreground (WM_ACTIVATEAPP) already
// says so for most of it, but not for a press that changes no foreground --
// on a window of another app that is in front already, or anywhere at all
// while the popup's opener is a window that never takes the foreground (an
// AppBarWindow: an app's bar menu stayed open over every other app). A
// low-level mouse hook sees every press, and is there only while a popup is.
// Presses on the app's own windows are left to DIL, which closes what they
// fall outside of.
HHOOK g_popup_mouse = nullptr;

LRESULT CALLBACK popup_mouse_proc(int code, WPARAM wp, LPARAM lp)
{
    if (code == HC_ACTION && (wp == WM_LBUTTONDOWN || wp == WM_RBUTTONDOWN || wp == WM_MBUTTONDOWN ||
                              wp == WM_XBUTTONDOWN || wp == WM_NCLBUTTONDOWN || wp == WM_NCRBUTTONDOWN))
    {
        const POINT pt   = ((const MSLLHOOKSTRUCT*)lp)->pt;
        const HWND  at   = ::WindowFromPoint(pt);
        const HWND  root = at ? ::GetAncestor(at, GA_ROOT) : nullptr;
        // Out of the hook first: it has to return at once, and a popup
        // closing is a frame's work.
        if (!own_window(root))
            dil::post([] {
                dismiss_popup_windows();
                dirty();
            });
    }
    return ::CallNextHookEx(g_popup_mouse, code, wp, lp);
}

// The hook follows the popups: on with the first, off with the last.
void popup_mouse_follow()
{
    bool any = false;
    for (NativeWin* nw : g_wins)
        any = any || (nw->kind == NativeWin::Kind::Popup && !nw->dead);
    if (any && !g_popup_mouse)
        g_popup_mouse = ::SetWindowsHookExW(WH_MOUSE_LL, &popup_mouse_proc, ::GetModuleHandleW(nullptr), 0);
    else if (!any && g_popup_mouse)
    {
        ::UnhookWindowsHookEx(g_popup_mouse);
        g_popup_mouse = nullptr;
    }
}

dil::input::Session* pop_open(dil::Popup& p)
{
    NativeWin* nw = new NativeWin();
    nw->kind    = NativeWin::Kind::Popup;
    nw->popup   = &p;
    nw->session = dil::input::new_session();
    g_wins.push_back(nw);
    popup_mouse_follow();
    dirty();
    return nw->session;
}

// Its window goes now; the rest waits for reap_native_windows(), since this
// may run inside a frame of a host walking the list.
void pop_close(dil::Popup& p)
{
    for (NativeWin* nw : g_wins)
        if (nw->kind == NativeWin::Kind::Popup && nw->popup == &p && !nw->dead)
        {
            destroy_native(*nw);
            nw->popup = nullptr;
            nw->dead  = true;
        }
    popup_mouse_follow();
    dirty();
}

bool pop_work_area(const void* session, const dil::Rect* at, dil::Rect& out)
{
    const HWND h = hwnd_for_session(session);
    if (!h)
        return false;
    const POINT o = client_origin(h);
    HMONITOR    mon = nullptr;
    if (at)
    {
        const RECT r{ o.x + (LONG)floorf(at->x), o.y + (LONG)floorf(at->y),
                      o.x + (LONG)ceilf(at->x + fmaxf(at->w, 1.0f)), o.y + (LONG)ceilf(at->y + fmaxf(at->h, 1.0f)) };
        mon = ::MonitorFromRect(&r, MONITOR_DEFAULTTONEAREST);
    }
    else
        mon = ::MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{ sizeof mi };
    if (!::GetMonitorInfoW(mon, &mi))
        return false;
    RECT work = mi.rcWork;
    // Opened from an auto-hide bar (or from a popup of its): the bar reserves
    // nothing, so the work area runs under it -- kept clear of where it stands
    // in sight all the same, as a popup of a bar that reserves its strip is.
    if (NativeWin* opener = win_for_session(session))
    {
        NativeWin* bar = opener->kind == NativeWin::Kind::Popup ? bar_of_popup(opener) : opener;
        RECT       br{};
        if (bar && bar->kind == NativeWin::Kind::Window && bar->ah_on && bar->hwnd && bar->w && bar->w->docked() &&
            ::MonitorFromWindow(bar->hwnd, MONITOR_DEFAULTTONEAREST) == mon && ::GetWindowRect(bar->hwnd, &br))
            switch (bar->w->appbar.edge)
            {
            case dil::WindowState::AppBar::Left:  work.left   = (std::max)(work.left, br.right);  break;
            case dil::WindowState::AppBar::Top:   work.top    = (std::max)(work.top, br.bottom);  break;
            case dil::WindowState::AppBar::Right: work.right  = (std::min)(work.right, br.left);  break;
            default:                              work.bottom = (std::min)(work.bottom, br.top);  break;
            }
    }
    out = dil::Rect{ (float)(work.left - o.x), (float)(work.top - o.y), (float)(work.right - work.left),
                     (float)(work.bottom - work.top) };
    return true;
}

const dil::PopupHost kPopupHost = { &pop_open, &pop_close, &pop_work_area };

// A popup's window is see-through, and its shape is what it draws: Windows
// 11's own rounding cut the style's rounded background at another radius,
// and its border drew a second outline. Neither, then; a Windows that does
// not know the attributes ignores them.
void no_frame_shape(HWND h)
{
    using SetAttr = HRESULT(WINAPI*)(HWND, DWORD, LPCVOID, DWORD);
    static SetAttr set = []() -> SetAttr {
        HMODULE dwm = ::LoadLibraryW(L"dwmapi.dll");
        return dwm ? (SetAttr)::GetProcAddress(dwm, "DwmSetWindowAttribute") : nullptr;
    }();
    if (!set)
        return;
    const DWORD square = 1;            // DWMWCP_DONOTROUND
    set(h, 33 /* DWMWA_WINDOW_CORNER_PREFERENCE */, &square, sizeof square);
    const DWORD no_border = 0xFFFFFFFE;   // DWMWA_COLOR_NONE
    set(h, 34 /* DWMWA_BORDER_COLOR */, &no_border, sizeof no_border);
}

void prepare_popup(NativeWin& nw)
{
    dil::Popup* const p = nw.popup;
    if (!p || !p->opened())
        return;
    const HWND owner = hwnd_for_session(p->owner_session());
    const dil::Rect f = p->window_frame();
    if (!owner || f.w <= 0.0f || f.h <= 0.0f)
        return;
    const POINT o = client_origin(owner);
    const int   x = o.x + (int)lroundf(f.x), y = o.y + (int)lroundf(f.y);
    const int   w = (int)lroundf(f.w), h = (int)lroundf(f.h);

    if (!nw.hwnd)
    {
        register_class();
        DWORD ex = WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW | g_backend.popup_ex_style;
        if (::GetWindowLongPtrW(owner, GWL_EXSTYLE) & WS_EX_TOPMOST)
            ex |= WS_EX_TOPMOST;
        nw.hwnd = ::CreateWindowExW(ex, g_class, L"", WS_POPUP, x, y, w, h, owner, nullptr,
                                    ::GetModuleHandleW(nullptr), nullptr);
        if (!nw.hwnd)
            return;
        no_frame_shape(nw.hwnd);
        made(nw);
        return;
    }
    RECT r{};
    ::GetWindowRect(nw.hwnd, &r);
    if (r.left != x || r.top != y || r.right - r.left != w || r.bottom - r.top != h)
        ::SetWindowPos(nw.hwnd, nullptr, x, y, w, h, SWP_NOZORDER | SWP_NOACTIVATE);
}

void prepare_window(NativeWin& nw)
{
    if (!nw.w || !nw.hwnd)
        return;
    dil::WindowState& w = *nw.w;
    const float s = window_scale(nw);

    // The scale moved under it with no move and no resize (Theme.desktopScale
    // written: an app's zoom setting). The window keeps its pixels, which are
    // other dp now: told to the .dil -- its x, y, width and height stayed the
    // old scale's until the next drag -- and held to its limits, which are dp.
    if (nw.shown && nw.reported_scale > 0.0f && fabsf(s - nw.reported_scale) > 0.0005f)
    {
        if (w.min_width | w.min_height | w.max_width | w.max_height)
            nw.pending |= kWantLimits;
        if (!(nw.pending & (kWantX | kWantY | kWantW | kWantH)))
            report(nw);
    }
    // A docked bar's strip is its thickness in dp: docked again at the new
    // scale, or it kept the old one's pixels (dock_k is the other hosts').
    if (w.docked() && nw.ab_applied && fabsf(s - nw.ab_scale) > 0.0005f)
        nw.pending |= kWantDock;

    // Its own width and height written again by the .dil (`camera.width =
    // 800`): what the window is, as `w.width = 800` through a property would.
    if (const dil::Item* r = w.root)
    {
        const float main = dil::desktop::scale() > 0.0f ? dil::desktop::scale() : 1.0f;
        if (r->w_mode == dil::SizeMode::Affine && r->w_frac == 0.0f && r->w_off > 0.0f)
        {
            const float dw = r->w_off / main;
            if (fabsf(dw - nw.declared_w) > 0.5f)
            {
                nw.declared_w = dw;
                w.width       = (int)lroundf(dw);
                nw.pending   |= kWantW;
            }
        }
        if (r->h_mode == dil::SizeMode::Affine && r->h_frac == 0.0f && r->h_off > 0.0f)
        {
            const float dh = r->h_off / main;
            if (fabsf(dh - nw.declared_h) > 0.5f)
            {
                nw.declared_h = dh;
                w.height      = (int)lroundf(dh);
                nw.pending   |= kWantH;
            }
        }
    }

    uint32_t want = nw.pending;
    nw.pending = 0;
    // A docked AppBarWindow's place and size are the dock's: what the .dil
    // writes of them is not heard.
    if (w.docked())
        want &= ~(kWantX | kWantY | kWantW | kWantH | kWantLimits);
    if (!want)
        return;
    if (want & kWantDock)
    {
        if (w.docked())
            appbar_dock(nw, true);
        else
        {
            // Floating now (or no longer a bar): off the shell's list, and
            // placed by its x, y, width and height like any Window. All of it
            // in sight: only a docked bar hides itself.
            appbar_remove(nw);
            nw.ab_applied = false;
            autohide_set(nw, false);
            appbar_backdrop(nw);
            want |= kWantX | kWantY | kWantW | kWantH;
        }
    }
    if (want & kWantVis)
        apply_visibility(nw, w.visibility);
    if ((want & kWantHold) && w.is_appbar())
        appbar_apply_hold(nw);
    if ((want & kWantKeep) && w.is_appbar())
        autohide_look(nw);
    if (want & (kWantW | kWantH))
        trace_appbar("window %p: size %dx%d to apply (visible %d, full %d)", (void*)nw.hwnd, w.width, w.height,
                     ::IsWindowVisible(nw.hwnd) ? 1 : 0, nw.full ? 1 : 0);
    if ((want & (kWantX | kWantY | kWantW | kWantH)) && !nw.full && !::IsZoomed(nw.hwnd) && !::IsIconic(nw.hwnd))
    {
        const bool move = (want & (kWantX | kWantY)) != 0;
        const bool size = (want & (kWantW | kWantH)) != 0;
        place_client(nw.hwnd, move, (int)lroundf((float)w.x * s), (int)lroundf((float)w.y * s), size,
                     (int)lroundf((float)(w.width > 0 ? w.width : 1) * s),
                     (int)lroundf((float)(w.height > 0 ? w.height : 1) * s));
    }
    if (want & kWantRaise)
    {
        ::SetWindowPos(nw.hwnd, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
        ::SetForegroundWindow(nw.hwnd);
    }
    if (want & kWantFocus)
        ::SetForegroundWindow(nw.hwnd);
    if (want & kWantLower)
        ::SetWindowPos(nw.hwnd, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    // New limits: a window already outside them is brought into them, since
    // WM_GETMINMAXINFO only stops the user's drags.
    if ((want & kWantLimits) && !nw.full && !::IsZoomed(nw.hwnd) && !::IsIconic(nw.hwnd))
    {
        RECT cr;
        ::GetClientRect(nw.hwnd, &cr);
        int cw = cr.right - cr.left, ch = cr.bottom - cr.top;
        if (w.min_width > 0)  cw = (std::max)(cw, (int)lroundf((float)w.min_width * s));
        if (w.min_height > 0) ch = (std::max)(ch, (int)lroundf((float)w.min_height * s));
        if (w.max_width > 0)  cw = (std::min)(cw, (int)lroundf((float)w.max_width * s));
        if (w.max_height > 0) ch = (std::min)(ch, (int)lroundf((float)w.max_height * s));
        if (cw != cr.right - cr.left || ch != cr.bottom - cr.top)
            place_client(nw.hwnd, false, 0, 0, true, cw, ch);
    }
    report(nw);
}

// Which window composes for an editor: the one its keys arrive in, and how
// far the window it is drawn in is from that one.
HWND ime_window_for(const dil::Item* editor, POINT& offset)
{
    offset = POINT{ 0, 0 };
    const void* surface = nullptr;
    const void* keys    = nullptr;
    bool        own     = false;
    if (!dil::overlay::layer_of(editor, surface, keys, own))
        return nullptr;
    const HWND key   = hwnd_for_session(keys);
    const HWND drawn = hwnd_for_session(surface);
    if (!key)
        return nullptr;
    if (drawn && drawn != key)
    {
        const POINT a = client_origin(drawn), b = client_origin(key);
        offset = POINT{ a.x - b.x, a.y - b.y };
    }
    return key;
}

uint64_t hash_bytes(uint64_t h, const void* data, size_t n)
{
    const uint8_t* p = (const uint8_t*)data;
    for (size_t i = 0; i < n; ++i)
    {
        h ^= p[i];
        h *= 1099511628211ull;
    }
    return h;
}

} // namespace

//-----------------------------------------------------------------------------
// The screens there are
//-----------------------------------------------------------------------------
//
// One per monitor, the primary first, in order. Its origin is the
// monitor's in physical pixels and its size in device-independent ones (
// way with mixed DPI, so screens side by side never overlap). The name is the
// device's (\\.\DISPLAY1); manufacturer, model and serial number come from
// the monitor's EDID, which the display driver keeps in the registry -- the
// manufacturer as its three-letter PNP id.

namespace {

std::vector<HMONITOR>                  g_monitors;   // in the order set_screens() was told
std::vector<std::pair<HWND, HMONITOR>> g_seen_on;    // the monitor each window was last on

bool edid_of(const wchar_t* device, std::vector<uint8_t>& out)
{
    DISPLAY_DEVICEW dd{};
    dd.cb = sizeof dd;
    if (!::EnumDisplayDevicesW(device, 0, &dd, EDD_GET_DEVICE_INTERFACE_NAME))
        return false;
    // \\?\DISPLAY#DEL4066#5&1a2b3c&0&UID4353#{...}: the model's key, then the instance's.
    const std::wstring id = dd.DeviceID;
    std::vector<std::wstring> parts;
    for (size_t at = 0;;)
    {
        const size_t hash = id.find(L'#', at);
        parts.push_back(id.substr(at, hash == std::wstring::npos ? std::wstring::npos : hash - at));
        if (hash == std::wstring::npos)
            break;
        at = hash + 1;
    }
    if (parts.size() < 3)
        return false;
    const std::wstring key = L"SYSTEM\\CurrentControlSet\\Enum\\DISPLAY\\" + parts[1] + L"\\" + parts[2] +
                             L"\\Device Parameters";
    HKEY k = nullptr;
    if (::RegOpenKeyExW(HKEY_LOCAL_MACHINE, key.c_str(), 0, KEY_READ, &k) != ERROR_SUCCESS)
        return false;
    DWORD type = 0, size = 0;
    bool  ok   = false;
    if (::RegQueryValueExW(k, L"EDID", nullptr, &type, nullptr, &size) == ERROR_SUCCESS && size >= 128)
    {
        out.resize(size);
        ok = ::RegQueryValueExW(k, L"EDID", nullptr, &type, out.data(), &size) == ERROR_SUCCESS;
    }
    ::RegCloseKey(k);
    return ok;
}

// EDID 1.3: the manufacturer's PNP id, the display-name and serial descriptors
// (else the serial number field), and the width in cm.
void parse_edid(const std::vector<uint8_t>& e, dil::screen::Info& s, int& mm_wide)
{
    const unsigned v = ((unsigned)e[8] << 8) | e[9];
    const char maker[4] = { (char)('A' - 1 + ((v >> 10) & 31)), (char)('A' - 1 + ((v >> 5) & 31)),
                            (char)('A' - 1 + (v & 31)), 0 };
    s.manufacturer = maker;
    mm_wide        = e[21] * 10;
    for (int d = 54; d + 18 <= 126; d += 18)
    {
        if (e[d] || e[d + 1] || e[d + 2])
            continue;   // a timing, not a descriptor
        std::string t;
        for (int i = d + 5; i < d + 18 && e[i] != 0x0A && e[i]; ++i)
            t += (char)e[i];
        while (!t.empty() && t.back() == ' ')
            t.pop_back();
        if (e[d + 3] == 0xFC)
            s.model = t;
        else if (e[d + 3] == 0xFF)
            s.serial_number = t;
    }
    if (s.serial_number.empty())
    {
        const uint32_t n = (uint32_t)e[12] | ((uint32_t)e[13] << 8) | ((uint32_t)e[14] << 16) | ((uint32_t)e[15] << 24);
        if (n)
            s.serial_number = std::to_string(n);
    }
}

int monitor_dpi(HMONITOR m)
{
    using GetDpi = HRESULT(WINAPI*)(HMONITOR, int, UINT*, UINT*);
    static GetDpi get = [] {
        HMODULE shcore = ::LoadLibraryW(L"shcore.dll");
        return shcore ? (GetDpi)::GetProcAddress(shcore, "GetDpiForMonitor") : (GetDpi) nullptr;
    }();
    UINT x = 96, y = 96;
    if (get && get(m, 0 /* MDT_EFFECTIVE_DPI */, &x, &y) == S_OK && x > 0)
        return (int)x;
    return 96;
}

// The monitor a dil::screen name ("\\.\DISPLAY2") stands for: g_monitors is in
// the order the screens were told in. Null for "" or a screen that is gone.
HMONITOR monitor_named(const std::string& name)
{
    if (name.empty())
        return nullptr;
    const std::vector<dil::screen::Info>& all = dil::screen::screens();
    for (size_t i = 0; i < all.size() && i < g_monitors.size(); ++i)
        if (all[i].name == name)
            return g_monitors[i];
    return nullptr;
}

BOOL CALLBACK add_monitor(HMONITOR m, HDC, LPRECT, LPARAM p)
{
    static_cast<std::vector<HMONITOR>*>((void*)p)->push_back(m);
    return TRUE;
}

void read_screens()
{
    std::vector<HMONITOR> all;
    ::EnumDisplayMonitors(nullptr, nullptr, &add_monitor, (LPARAM)&all);
    std::vector<HMONITOR>          kept;
    std::vector<dil::screen::Info> list;
    for (int pass = 0; pass < 2; ++pass)   // the primary first
        for (HMONITOR m : all)
        {
            MONITORINFOEXW mi{};
            mi.cbSize = sizeof mi;
            if (!::GetMonitorInfoW(m, &mi) || ((mi.dwFlags & MONITORINFOF_PRIMARY) != 0) != (pass == 0))
                continue;
            const int   dpi = monitor_dpi(m);
            const float k   = (float)dpi / 96.0f;
            const int   wpx = mi.rcMonitor.right - mi.rcMonitor.left;
            dil::screen::Info s;
            s.name               = narrow(mi.szDevice, -1);
            s.x                  = (float)mi.rcMonitor.left;
            s.y                  = (float)mi.rcMonitor.top;
            s.width              = (float)wpx / k;
            s.height             = (float)(mi.rcMonitor.bottom - mi.rcMonitor.top) / k;
            s.avail_x            = (float)mi.rcWork.left;
            s.avail_y            = (float)mi.rcWork.top;
            s.avail_width        = (float)(mi.rcWork.right - mi.rcWork.left) / k;
            s.avail_height       = (float)(mi.rcWork.bottom - mi.rcWork.top) / k;
            s.device_pixel_ratio = k;
            int mm_wide = 0;
            std::vector<uint8_t> edid;
            if (edid_of(mi.szDevice, edid))
                parse_edid(edid, s, mm_wide);
            if (s.model.empty())
            {
                DISPLAY_DEVICEW dd{};
                dd.cb = sizeof dd;
                if (::EnumDisplayDevicesW(mi.szDevice, 0, &dd, 0))
                    s.model = narrow(dd.DeviceString, -1);
            }
            s.pixel_density = mm_wide > 0 ? (float)wpx / (float)mm_wide : (float)dpi / 25.4f;
            list.push_back(s);
            kept.push_back(m);
        }
    g_monitors = kept;
    dil::screen::set_screens(list);
}

HWND hwnd_of(const dil::WindowState* w)
{
    if (!w)
        return g_owner;
    NativeWin* nw = win_for(*w);
    return nw ? nw->hwnd : nullptr;
}

int screen_of_window(const dil::WindowState* w)
{
    const HWND h = hwnd_of(w);
    if (!h)
        return 0;
    const HMONITOR m = ::MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST);
    for (size_t i = 0; i < g_monitors.size(); ++i)
        if (g_monitors[i] == m)
            return (int)i;
    return 0;
}

// Into the other monitor's work area, as far from its corner as it was from
// this one's, and kept inside it; a maximised window comes back maximised.
void move_window_to_screen(const dil::WindowState* w, int i)
{
    const HWND h = hwnd_of(w);
    if (!h || i < 0 || i >= (int)g_monitors.size())
        return;
    MONITORINFO from{}, to{};
    from.cbSize = to.cbSize = sizeof(MONITORINFO);
    if (!::GetMonitorInfoW(::MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST), &from) ||
        !::GetMonitorInfoW(g_monitors[(size_t)i], &to))
        return;
    const bool zoomed = ::IsZoomed(h) != FALSE;
    if (zoomed)
        ::ShowWindow(h, SW_RESTORE);
    RECT r{};
    ::GetWindowRect(h, &r);
    const int ww = r.right - r.left, wh = r.bottom - r.top;
    int x = to.rcWork.left + (r.left - from.rcWork.left);
    int y = to.rcWork.top + (r.top - from.rcWork.top);
    if (x + ww > to.rcWork.right)  x = to.rcWork.right - ww;
    if (y + wh > to.rcWork.bottom) y = to.rcWork.bottom - wh;
    if (x < to.rcWork.left) x = to.rcWork.left;
    if (y < to.rcWork.top)  y = to.rcWork.top;
    ::SetWindowPos(h, nullptr, x, y, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    if (zoomed)
        ::ShowWindow(h, SW_MAXIMIZE);
    screens_check(false);
}

} // namespace

void screens_check(bool displays_changed)
{
    if (displays_changed)
        read_screens();
    bool moved = displays_changed;
    std::vector<HWND> hs;
    if (g_owner)
        hs.push_back(g_owner);
    for (NativeWin* nw : g_wins)
        if (nw->kind == NativeWin::Kind::Window && nw->hwnd && !nw->dead)
            hs.push_back(nw->hwnd);
    std::vector<std::pair<HWND, HMONITOR>> now;
    for (HWND h : hs)
    {
        const HMONITOR m = ::MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST);
        bool known = false;
        for (const auto& was : g_seen_on)
            if (was.first == h)
            {
                known = true;
                moved = moved || was.second != m;
            }
        moved = moved || !known;
        now.push_back({ h, m });
    }
    g_seen_on.swap(now);
    if (moved)
        dil::screen::window_screen_changed();
}

//-----------------------------------------------------------------------------
// Taskbar buttons
//-----------------------------------------------------------------------------

namespace {
void (*g_taskbar_hook)(HWND) = nullptr;
} // namespace

HWND hwnd_for_window(const dil::WindowState* w)
{
    return hwnd_for_state(w);
}

const dil::WindowState* window_for_hwnd(HWND h)
{
    if (!h)
        return nullptr;
    if (h == g_owner)
        return &dil::main_window();
    const NativeWin* nw = win_for(h);
    return nw && nw->kind == NativeWin::Kind::Window && !nw->dead ? nw->w : nullptr;
}

UINT taskbar_button_created_id()
{
    static const UINT id = ::RegisterWindowMessageW(L"TaskbarButtonCreated");
    return id;
}

bool taskbar_button_message(HWND hwnd, UINT msg)
{
    // Registered messages are 0xC000..0xFFFF: anything below is not it, and
    // costs no more than this compare.
    if (msg < 0xC000)
        return false;
    const UINT id = taskbar_button_created_id();
    if (!id || msg != id)
        return false;
    if (g_taskbar_hook)
        g_taskbar_hook(hwnd);
    return true;
}

void set_taskbar_button_hook(void (*fn)(HWND hwnd))
{
    g_taskbar_hook = fn;
}

void redock_appbars_with_new_shell()
{
    for (NativeWin* nw : g_wins)
        if (nw->hwnd && nw->w && nw->w->is_appbar() && nw->w->docked() && (!nw->ab_registered || appbar_stale(*nw)))
        {
            trace_appbar("bar %p: a new shell: registered with it now", (void*)nw->hwnd);
            nw->ab_registered = false;   // the old Explorer is gone: no ABM_REMOVE to send it
            nw->ab_applied    = false;
            appbar_dock(*nw, true);
        }
}

void set_appbar_work_area_fix(bool on)
{
    trace_appbar("work-area fix %s", on ? "on" : "off");
    g_appbar_wa_fix = on;
    // The bars already docked correct their monitors now -- docked again in
    // full: with the fix their strips take the whole edge (appbar_dock).
    for (NativeWin* nw : g_wins)
        if (nw->hwnd && nw->w && nw->w->docked())
            appbar_dock(*nw, true);
}

// The app has set the title bars' variant itself (set_window_titles_dark): the
// system's light or dark no longer decides it (follow_system_titles_dark). An
// app drawing its own theme had its windows' title bars put back to Windows'
// variant at every theme, accent or text size change -- a light title bar over
// a dark page until the window was opened again.
static bool g_titles_app_owned = false;

static void apply_titles_dark(bool dark)
{
    g_titles_dark = dark;
    for (NativeWin* nw : g_wins)
        if (nw->kind == NativeWin::Kind::Window && nw->hwnd)
            dark_title_bar(nw->hwnd, dark);
}

void set_window_titles_dark(bool dark)
{
    g_titles_app_owned = true;
    apply_titles_dark(dark);
}

void follow_system_titles_dark(bool dark)
{
    if (!g_titles_app_owned)
        apply_titles_dark(dark);
}

void install_window_elements(const wchar_t* class_name, const char* log_name, const WindowBackend& backend,
                             HWND owner, bool popups)
{
    g_class    = class_name;
    g_log_name = log_name;
    g_backend  = backend;
    g_owner    = owner;
    dil::set_window_host(&kWindowHost);
    dil::set_window_hook(&win_changed);
    if (popups)
        dil::set_popup_host(&kPopupHost);
    // A drag from another program over a bar: an auto-hide one comes for it.
    set_external_drag_listener(&autohide_external_drag);
    set_ime_window(&ime_window_for);
    // The screens there are, and which one each window is on.
    read_screens();
    dil::screen::set_window_screen_hooks(&screen_of_window, &move_window_to_screen);
    screens_check(false);
}

const std::vector<NativeWin*>& native_windows() { return g_wins; }

void reap_native_windows()
{
    for (size_t i = g_wins.size(); i-- > 0;)
    {
        NativeWin* nw = g_wins[i];
        if (!nw->dead)
            continue;
        destroy_native(*nw);
        dil::input::delete_session(nw->session);
        g_wins.erase(g_wins.begin() + (std::ptrdiff_t)i);
        delete nw;
    }
}

float native_scale(const NativeWin& nw)
{
    if (nw.kind == NativeWin::Kind::Popup)
    {
        const NativeWin* o = nw.popup ? win_for_session(nw.popup->owner_session()) : nullptr;
        return o && o->kind == NativeWin::Kind::Window ? window_scale(*o) : dil::desktop::scale();
    }
    return window_scale(nw);
}

bool native_window_size_pending(const NativeWin& nw)
{
    if (nw.kind != NativeWin::Kind::Window || !nw.w || nw.w->docked())
        return false;
    // Set through the Window's own properties (`width: ...` re-evaluated):
    // win_changed() marked it pending for the next prepare.
    if (nw.pending != 0)
        return true;
    const dil::Item* r = nw.w->root;
    if (!r)
        return false;
    const float main = dil::desktop::scale() > 0.0f ? dil::desktop::scale() : 1.0f;
    if (r->w_mode == dil::SizeMode::Affine && r->w_frac == 0.0f && r->w_off > 0.0f &&
        fabsf(r->w_off / main - nw.declared_w) > 0.5f)
        return true;
    return r->h_mode == dil::SizeMode::Affine && r->h_frac == 0.0f && r->h_off > 0.0f &&
           fabsf(r->h_off / main - nw.declared_h) > 0.5f;
}

void prepare_native_window(NativeWin& nw)
{
    if (nw.dead)
        return;
    if (nw.kind == NativeWin::Kind::Popup)
        prepare_popup(nw);
    else
        prepare_window(nw);
}

void feed_native_window(NativeWin& nw, double t)
{
    feed_pointer(nw.in, nw.held, nw.at, nw.hovering, t, nw.session);
    // An auto-hide bar on its way in or out: this frame's step of the slide.
    autohide_step(nw);
    // An auto-hide bar: whether it stays in sight, now that what its window's
    // messages said is in (the pointer on it or gone, its buttons held or let
    // go) -- and every popup's coming and going asked for this frame too.
    if (nw.ah_on)
        autohide_look(nw);
    // The pointer left after whatever it did first in this frame: that is
    // heard, then the leaving, and coming back to the same spot hovers again.
    if (nw.left)
    {
        trace_leave("fed leave hwnd %p hovering %d", (void*)nw.hwnd, nw.hovering ? 1 : 0);
        nw.left = false;
        if (nw.hovering)
        {
            dil::input::leave(t, nw.session);
            nw.hovering = false;
        }
        nw.at = dil::Vec2(-1.0e9f, -1.0e9f);
        // And the point it left from is forgotten: still `valid`, it differed
        // from `at` in the next frame and hovered the same spot again -- in a
        // window that draws on its own (a taskbar's clock, once a second) the
        // hover stuck after the pointer had gone. A move over it sets it again.
        nw.in.valid = false;
        // What the leave changes (a hovered button's colour) is drawn by the
        // frame after this one: the host asks for it (left_fed). Without it
        // nothing asked, and the hover went only when something else drew --
        // up to a second later on a taskbar whose clock is all that draws
        // (PLAN an app D9, DIL_TRACE_LEAVE: the leave fed at once, the hover
        // gone a clock tick later). Not dil::want_next_frame() here: the
        // window's frame has not begun, and beginning it forgets the wish.
        nw.left_fed = true;
    }
}

bool native_window_changed(NativeWin& nw, const dil::DrawList& dl)
{
    uint64_t h = 1469598103934665603ull;
    h = hash_bytes(h, &nw.fb_w, sizeof nw.fb_w);
    h = hash_bytes(h, &nw.fb_h, sizeof nw.fb_h);
    h = dil::desktop::hash_draw_list(h, dl);
    // A picture rewritten in place -- an AnimatedImage's next frame, a video
    // frame -- keeps its name and its quad: only its version says it moved
    // (review 2026-11-04: such a Window showed the first frame for good).
    for (const dil::DrawCmd& c : dl.commands())
    {
        const uint32_t v = dil::texture_version(c.tex);
        h = hash_bytes(h, &v, sizeof v);
    }
    for (const dil::CustomEffect& ce : dl.customs())
        for (dil::TextureId t : ce.tex)
        {
            const uint32_t v = dil::texture_version(t);
            h = hash_bytes(h, &v, sizeof v);
        }
    // A layer or an effect may change with nothing else doing so -- a shader's
    // time: always drawn. (Pass 0 is the screen, which every list has: asking
    // whether there were any passes at all was always true, and every window
    // was drawn and presented again at every frame.)
    const bool effects = dl.passes().size() > 1 || !dl.customs().empty();
    if (!nw.stale && !effects && h == nw.drawn)
        return false;
    nw.drawn = h;
    nw.stale = false;
    return true;
}

void native_window_presented(NativeWin& nw)
{
    if (nw.shown || !nw.hwnd)
        return;
    nw.shown = true;
    if (nw.kind == NativeWin::Kind::Popup)
    {
        // Shown and put on top without its owner: Windows keeps an owned window
        // above its owner, and a plain ShowWindow / HWND_TOP lifted the owner up
        // with it -- a tip of a window under another one (the hover delay ran
        // out after Files' settings window opened over it) brought the whole
        // window back over the one the user had just opened.
        ::SetWindowPos(nw.hwnd, HWND_TOP, 0, 0, 0, 0,
                       SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_SHOWWINDOW);
        return;
    }
    apply_visibility(nw, nw.w ? nw.w->visibility : 2);
    report(nw);
}

void native_window_not_presented(NativeWin& nw)
{
    nw.stale = true;
    nw.drawn = 0;
}

bool native_windows_need_frames()
{
    for (const NativeWin* nw : g_wins)
    {
        if (nw->dead || nw->kind != NativeWin::Kind::Window || !nw->w || !nw->w->independent)
            continue;
        // Not made or not shown yet (its first frame shows it), or up and not
        // minimised itself.
        if (!nw->hwnd || !nw->shown || (::IsWindowVisible(nw->hwnd) && !::IsIconic(nw->hwnd)))
            return true;
    }
    return false;
}

namespace {

// The system's timer tick made 1 ms, or given back: winmm's, looked up (as
// dwmapi's above are) so that nothing new is linked.
void fine_timer_tick(bool on)
{
    using Period = UINT(WINAPI*)(UINT);
    static HMODULE winmm = ::LoadLibraryW(L"winmm.dll");
    static Period  begin = winmm ? (Period)::GetProcAddress(winmm, "timeBeginPeriod") : nullptr;
    static Period  end   = winmm ? (Period)::GetProcAddress(winmm, "timeEndPeriod") : nullptr;
    if (on ? begin != nullptr : end != nullptr)
        (on ? begin : end)(1);
}

// The windows whose modal-frame timer is on.
std::vector<HWND> g_modal_timers;

} // namespace

void modal_frames_start(HWND hwnd, UINT_PTR timer_id)
{
    if (!hwnd)
        return;
    if (std::find(g_modal_timers.begin(), g_modal_timers.end(), hwnd) == g_modal_timers.end())
    {
        if (g_modal_timers.empty())
            fine_timer_tick(true);
        g_modal_timers.push_back(hwnd);
    }
    ::SetTimer(hwnd, timer_id, USER_TIMER_MINIMUM, nullptr);
}

void modal_frames_stop(HWND hwnd, UINT_PTR timer_id)
{
    const auto it = std::find(g_modal_timers.begin(), g_modal_timers.end(), hwnd);
    if (it == g_modal_timers.end())
        return;
    ::KillTimer(hwnd, timer_id);
    g_modal_timers.erase(it);
    if (g_modal_timers.empty())
        fine_timer_tick(false);
}

bool mouse_buttons_up()
{
    return !(::GetAsyncKeyState(VK_LBUTTON) & 0x8000) && !(::GetAsyncKeyState(VK_RBUTTON) & 0x8000) &&
           !(::GetAsyncKeyState(VK_MBUTTON) & 0x8000);
}

void dismiss_popup_windows()
{
    dil::popup_dismiss_windows();
}

bool only_bar_popups()
{
    for (NativeWin* p : g_wins)
        if (p->kind == NativeWin::Kind::Popup && !p->dead && !bar_of_popup(p))
            return false;
    return true;
}

bool trace_leave_on()
{
    static const bool on = [] {
        char   v[4] = {};
        size_t n    = 0;
        return getenv_s(&n, v, sizeof v, "DIL_TRACE_LEAVE") == 0 && n > 0 && v[0] == '1';
    }();
    return on;
}

void trace_leave(const char* fmt, ...)
{
    if (!trace_leave_on())
        return;
    char    line[256];
    int     at = snprintf(line, sizeof line, "[dil-leave] %10.1f ms  ", (double)::GetTickCount64());
    LARGE_INTEGER f, c;
    if (::QueryPerformanceFrequency(&f) && ::QueryPerformanceCounter(&c))
        at = snprintf(line, sizeof line, "[dil-leave] %12.1f ms  ", (double)c.QuadPart * 1000.0 / (double)f.QuadPart);
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line + at, sizeof line - (size_t)at - 2, fmt, ap);
    va_end(ap);
    strcat_s(line, "\n");
    ::OutputDebugStringA(line);
}

// DIL_TRACE_APPBAR=1: what docked bars do with the shell -- ABM_NEW and
// ABM_SETPOS and what they gave, TaskbarCreated, the work-area changes they
// answer, the work-area fix -- to OutputDebugString, on the same clock as
// trace_leave (QueryPerformanceCounter ms).
bool trace_appbar_on()
{
    static const bool on = [] {
        char   v[4] = {};
        size_t n    = 0;
        return getenv_s(&n, v, sizeof v, "DIL_TRACE_APPBAR") == 0 && n > 0 && v[0] == '1';
    }();
    return on;
}

void trace_appbar(const char* fmt, ...)
{
    if (!trace_appbar_on())
        return;
    char          line[320];
    int           at = 0;
    LARGE_INTEGER f, c;
    if (::QueryPerformanceFrequency(&f) && ::QueryPerformanceCounter(&c))
        at = snprintf(line, sizeof line, "[dil-appbar] %12.1f ms  ", (double)c.QuadPart * 1000.0 / (double)f.QuadPart);
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line + at, sizeof line - (size_t)at - 2, fmt, ap);
    va_end(ap);
    strcat_s(line, "\n");
    ::OutputDebugStringA(line);
}

void release_window_pointers()
{
    for (NativeWin* nw : g_wins)
    {
        if (nw->held)
        {
            dil::input::cancel(now_seconds(), nw->session);
            nw->held = 0;
        }
        nw->in.changes.clear();
        nw->in.left_down = false;
    }
}

} // namespace win32
} // namespace desktop
} // namespace dil

#endif // _WIN32
