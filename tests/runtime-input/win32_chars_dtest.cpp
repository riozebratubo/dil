// Windows text that comes as WM_CHAR with no key-down that typed it (review
// 2026-11-01c): SendInput's KEYEVENTF_UNICODE (VK_PACKET -- a password
// manager's auto-type), an Alt+Numpad code, a character outside the BMP (two
// WM_CHARs). Only the character a key-down peeked was typed, so all of these
// were dropped. And the WM_CHAR a key-down did type must not type twice.
//
//   .\tests\runtime-input\win32-chars-dtest.ps1
#include "win32-chars-probe.dil.h"

#include "dil/runtime/dil_text_edit.h"
#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#if defined(_WIN32)
#include "dil/support/dil_desktop_win32.h"
#endif

#include <string>

using dil::test::Screen;

namespace {

dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 600.0f;
    o.height = 200.0f;
    o.scale  = 1.0f;
    return o;
}

#if defined(_WIN32)
namespace w32 = dil::desktop::win32;

// Every WM_CHAR queued for `hwnd`, through the handler a window procedure calls.
void drain(Screen<ui::Win32CharsProbe>& s, HWND hwnd)
{
    MSG m;
    while (::PeekMessageW(&m, hwnd, WM_CHAR, WM_CHAR, PM_REMOVE))
        w32::char_message(m.message, m.wParam, s.now(), s.session());
    s.frame();
}
#endif

} // namespace

DIL_TEST(Win32Chars, text_with_no_key_down)
{
#if !defined(_WIN32)
    DIL_SKIP("Windows' messages: run on Windows");
#else
    Screen<ui::Win32CharsProbe> s(opts());
    s.tap("TextInput");
    auto* in = dynamic_cast<dil::TextInput*>(s.find("TextInput").item());
    VERIFY(in != nullptr);

    // An Alt+Numpad code, or SendInput's unicode: a WM_CHAR alone.
    w32::char_message(WM_CHAR, 0xE9, s.now(), s.session());   // é
    // A character outside the BMP, as its two halves.
    w32::char_message(WM_CHAR, 0xD83D, s.now(), s.session());
    w32::char_message(WM_CHAR, 0xDE00, s.now(), s.session());   // U+1F600
    // A control character types nothing (its key said what it does).
    w32::char_message(WM_CHAR, 0x08, s.now(), s.session());
    // A second half with no first is nothing.
    w32::char_message(WM_CHAR, 0xDE00, s.now(), s.session());
    s.frame();
    COMPARE(in->text(), std::string("\xC3\xA9\xF0\x9F\x98\x80"));

    // A message-only window to queue WM_CHARs behind a key-down, as
    // TranslateMessage does.
    HWND hwnd = ::CreateWindowExW(0, L"STATIC", L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, nullptr, nullptr);
    VERIFY(hwnd != nullptr);

    // A key-down that types its character: the WM_CHAR behind it is not typed
    // again.
    ::PostMessageW(hwnd, WM_CHAR, 'x', 0);
    w32::key_message(hwnd, WM_KEYDOWN, 'X', 0, s.now(), w32::KeyOptions{}, nullptr, s.session());
    drain(s, hwnd);
    COMPARE(in->text(), std::string("\xC3\xA9\xF0\x9F\x98\x80x"));

    // A dead key then a letter it does not combine with: two characters behind
    // one key-down; the key types the first, the second comes on its own.
    ::PostMessageW(hwnd, WM_CHAR, 0xB4, 0);   // ´
    ::PostMessageW(hwnd, WM_CHAR, 'q', 0);
    w32::key_message(hwnd, WM_KEYDOWN, 'Q', 0, s.now(), w32::KeyOptions{}, nullptr, s.session());
    drain(s, hwnd);
    COMPARE(in->text(), std::string("\xC3\xA9\xF0\x9F\x98\x80x\xC2\xB4q"));

    // VK_PACKET: a key with no name, whose WM_CHAR is the text.
    ::PostMessageW(hwnd, WM_CHAR, 0xE7, 0);   // ç
    w32::key_message(hwnd, WM_KEYDOWN, VK_PACKET, 0, s.now(), w32::KeyOptions{}, nullptr, s.session());
    drain(s, hwnd);
    COMPARE(in->text(), std::string("\xC3\xA9\xF0\x9F\x98\x80x\xC2\xB4q\xC3\xA7"));

    ::DestroyWindow(hwnd);
#endif
}

// A click is Shift-click only when the click says so (review 2026-11-14). What
// a mouse press asked of Shift and Ctrl (an editor's Shift+click extends the
// selection, a TableView's Ctrl+click toggles a cell) was the last key event's
// modifiers. A Shift let go while another window had the keyboard -- the
// screenshot tool Win+Shift+S opened, a Ctrl+click that opened a browser --
// never reached the app, and every plain click after it extended the selection
// until some key was pressed. The button's own message says what is held.
DIL_TEST(Win32Chars, a_click_reads_its_own_modifiers)
{
#if !defined(_WIN32)
    DIL_SKIP("Windows' messages: run on Windows");
#else
    Screen<ui::Win32CharsProbe> s(opts());
    s.tap("TextInput");
    auto* in = dynamic_cast<dil::TextInput*>(s.find("TextInput").item());
    VERIFY(in != nullptr);
    s.type("hello world");
    COMPARE(in->cursor_position(), 11);

    HWND hwnd = ::CreateWindowExW(0, L"STATIC", L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, nullptr, nullptr);
    VERIFY(hwnd != nullptr);
    w32::PointerInput pin;
    uint8_t           held     = 0;
    dil::Vec2         at       = dil::Vec2(-1.0f, -1.0f);
    bool              hovering = false;
    auto click = [&](WPARAM keys, int x, int y) {
        w32::pointer_message(hwnd, WM_LBUTTONDOWN, MK_LBUTTON | keys, MAKELPARAM(x, y), pin);
        w32::feed_pointer(pin, held, at, hovering, s.now(), s.session());
        s.frame();
        w32::pointer_message(hwnd, WM_LBUTTONUP, keys, MAKELPARAM(x, y), pin);
        w32::feed_pointer(pin, held, at, hovering, s.now(), s.session());
        s.frames(30);   // past the double-click time: each click a first one
    };

    // Shift goes down in the app, and comes up in another window.
    s.key_down(dil::keys::Key_Shift, dil::keys::ShiftModifier);
    click(0, 3, 20);
    COMPARE(in->selection_start(), in->selection_end());
    VERIFY(in->cursor_position() <= 1);

    // Shift held by the click's own word, though no key said so: it extends.
    click(MK_SHIFT, 390, 20);
    COMPARE(in->selection_start(), 0);
    COMPARE(in->selection_end(), 11);

    // And a plain one after it places the caret again.
    click(0, 390, 20);
    COMPARE(in->selection_start(), in->selection_end());
    ::DestroyWindow(hwnd);
#endif
}

// A key of its own beyond ASCII (review 2026-11-07): ABNT2's c-cedilla key (VK_OEM_1) is the Key_Ccedilla
// (0xC7, the upper case). key_from_vk() named only ASCII punctuation, so the key had no name: no key event, and
// its WM_CHAR came alone with key 0. US's key in that place stays ';'.
DIL_TEST(Win32Chars, key_beyond_ascii)
{
#if !defined(_WIN32)
    DIL_SKIP("Windows' keyboard layouts: run on Windows");
#else
    HKL       held[64];
    const int n_held = ::GetKeyboardLayoutList(64, held);
    const HKL was    = ::GetKeyboardLayout(0);
    auto      named  = [&](const wchar_t* klid) -> int {
        const HKL kl = ::LoadKeyboardLayoutW(klid, KLF_NOTELLSHELL);
        if (!kl)
            return -1;
        bool had = false;
        for (int i = 0; i < n_held; ++i)
            had = had || held[i] == kl;
        ::ActivateKeyboardLayout(kl, 0);   // this thread's: MapVirtualKeyW reads it
        bool      keypad = false;
        const int key    = w32::key_from_vk(VK_OEM_1, false, false, keypad);
        ::ActivateKeyboardLayout(was, 0);
        if (!had)
            ::UnloadKeyboardLayout(kl);   // not left in the user's list
        return key;
    };
    const int br = named(L"00000416");   // Portuguese (Brazil ABNT)
    const int us = named(L"00000409");
    if (br < 0 || us < 0)
        DIL_SKIP("the ABNT2 or US layout could not be loaded");
    COMPARE(br, 0xC7);
    COMPARE(us, (int)';');
#endif
}
