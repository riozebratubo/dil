// The Mac layer, driven as Cocoa drives it: see CMakeLists.txt.
#include "dil/runtime/dil_a11y.h"
#include "dil/runtime/dil_input.h"
#include "dil/runtime/dil_keycodes.h"
#include "dil/runtime/dil_screen.h"
#include "dil/runtime/dil_text_edit.h"
#include "dil/render/dil_font.h"
#include "dil/platform/dil_platform.h"
#include "dil/platform/dil_platform_macos.h"
#include "dil/support/dil_desktop.h"
#include "dil/support/macos/dil_a11y_cocoa.h"
#include "dil/support/macos/dil_desktop_cocoa.h"
#include "dil/test/dil_test.h"

#import <AppKit/AppKit.h>
#import <Carbon/Carbon.h>

#include <string>
#include <vector>

namespace mac = dil::desktop::mac;
using namespace dil::keys;

namespace {

std::unique_ptr<mac::Display> g_display;

// What reached the screen through the host's filter: key, mods, text.
struct Seen { int key; int mods; std::string text; bool down; };
std::vector<Seen> g_seen;

mac::Display& display()
{
    if (!g_display)
    {
        mac::start_application("macos_test", mac::AppCallbacks(), false);
        g_display = mac::create_display();
        mac::WindowSpec spec;
        spec.title  = "macos_test";
        spec.width  = 400;
        spec.height = 300;
        spec.hidden = true;
        spec.surface = mac::Surface::GL;
        g_display->open(spec);
        mac::set_key_filter(+[](int key, int mods, bool down, bool) {
            (void)key; (void)mods; (void)down;
            return false;
        });
        mac::install_ime_hooks();
    }
    return *g_display;
}

NSView* view() { return (__bridge NSView*)display().ns_view(); }

NSEvent* key_event(NSEventType type, unsigned short code, NSString* chars, NSString* bare, NSEventModifierFlags mods)
{
    return [NSEvent keyEventWithType:type location:NSZeroPoint modifierFlags:mods timestamp:0
                        windowNumber:[(__bridge NSWindow*)display().ns_window() windowNumber] context:nil
                          characters:chars charactersIgnoringModifiers:bare isARepeat:NO keyCode:code];
}

// The keys the view delivered, read back from dil::input's own record (every key, taken or not).
uint32_t press(unsigned short code, NSString* chars, NSEventModifierFlags mods)
{
    NSEvent* down = key_event(NSEventTypeKeyDown, code, chars, chars.lowercaseString, mods);
    [view() keyDown:down];
    NSEvent* up = key_event(NSEventTypeKeyUp, code, chars, chars.lowercaseString, mods);
    [view() keyUp:up];
    return 0;
}

} // namespace

DIL_TEST(MacKeys, table)
{
    bool kp = false;
    DIL_EXPECT_COMPARE(mac::dil_key_from_mac(kVK_ANSI_A, U"a", kp), (int)'A');
    DIL_EXPECT_COMPARE(mac::dil_key_from_mac(kVK_LeftArrow, U"\U0000F702", kp), (int)Key_Left);
    DIL_EXPECT_COMPARE(mac::dil_key_from_mac(kVK_Return, U"\r", kp), (int)Key_Return);
    DIL_EXPECT_COMPARE(mac::dil_key_from_mac(kVK_ANSI_Keypad5, U"5", kp), (int)'5');
    DIL_EXPECT(kp);
    DIL_EXPECT_COMPARE(mac::dil_key_from_mac(kVK_F11, U"", kp), (int)Key_F11);
    DIL_EXPECT_COMPARE(mac::dil_key_from_mac(kVK_ANSI_Semicolon, U"ç", kp), 0xC7);   // a layout's own letter
    // ⌘ is physical Meta, logical Control.
    DIL_EXPECT_COMPARE(from_host(mac::dil_mods_from_mac(NSEventModifierFlagCommand)), (int)ControlModifier);
    DIL_EXPECT_COMPARE(from_host(mac::dil_mods_from_mac(NSEventModifierFlagControl)), (int)MetaModifier);
    DIL_EXPECT_COMPARE(from_host(mac::dil_mods_from_mac(NSEventModifierFlagOption | NSEventModifierFlagShift)),
                       (int)(AltModifier | ShiftModifier));
}

DIL_TEST(MacView, keys_through_nsevents)
{
    display();
    dil::input::reset();
    // ⌘C arrives as Ctrl+C with no text; ⌥E types a dead key's base (here: plain text through the view).
    g_seen.clear();
    mac::set_key_filter(+[](int key, int mods, bool down, bool) {
        g_seen.push_back({ key, mods, "", down });
        return true;   // taken here: the suite only looks
    });
    press(kVK_ANSI_C, @"c", NSEventModifierFlagCommand);
    press(kVK_ANSI_LeftBracket, @"[", NSEventModifierFlagCommand);
    press(kVK_Escape, @"\x1b", 0);
    mac::set_key_filter(nullptr);
    DIL_VERIFY(g_seen.size() >= 6);
    DIL_EXPECT_COMPARE(g_seen[0].key, (int)'C');
    DIL_EXPECT_COMPARE(g_seen[0].mods, (int)ControlModifier);
    DIL_EXPECT(g_seen[0].down && !g_seen[1].down);
    DIL_EXPECT_COMPARE(g_seen[2].key, (int)Key_Back);   // ⌘[ is Back (decision 11)
    DIL_EXPECT_COMPARE(g_seen[2].mods, 0);
    DIL_EXPECT_COMPARE(g_seen[4].key, (int)Key_Escape);
}

DIL_TEST(MacView, mouse_and_precise_scroll)
{
    display();
    mac::Window& w = display().window();
    w.in.changes.clear();
    NSWindow* nw = (__bridge NSWindow*)display().ns_window();
    // (10, 20) points from the content's top-left, in window coordinates (bottom-left).
    const NSRect cr = [nw contentRectForFrameRect:nw.frame];
    const NSPoint p = NSMakePoint(10, cr.size.height - 20);
    NSEvent* d = [NSEvent mouseEventWithType:NSEventTypeLeftMouseDown location:p modifierFlags:0 timestamp:0
                                windowNumber:nw.windowNumber context:nil eventNumber:0 clickCount:1 pressure:1];
    [view() mouseDown:d];
    DIL_VERIFY(w.in.changes.size() == 1);
    const float s = w.scale;
    DIL_EXPECT(fabsf(w.in.changes[0].x - 10 * s) < 0.5f && fabsf(w.in.changes[0].y - 20 * s) < 0.5f);
    DIL_EXPECT(w.in.changes[0].down && w.in.changes[0].button == dil::kLeftButton);
    w.in.changes.clear();
    // A trackpad's precise scroll: 40 points are a notch.
    CGEventRef ce = CGEventCreateScrollWheelEvent(nullptr, kCGScrollEventUnitPixel, 1, 80);
    CGEventSetIntegerValueField(ce, kCGScrollWheelEventIsContinuous, 1);
    NSEvent* sc = [NSEvent eventWithCGEvent:ce];
    CFRelease(ce);
    w.in.wheel_y = 0;
    [view() scrollWheel:sc];
    DIL_EXPECT(sc.hasPreciseScrollingDeltas);
    DIL_EXPECT(fabsf(w.in.wheel_y - (float)sc.scrollingDeltaY / 40.0f) < 0.01f && w.in.wheel_y > 0.0f);
}

DIL_TEST(MacView, input_method)
{
    display();
    dil::TextInput t;
    t.set_focus(true);
    dil::ime_show(t);
    NSView<NSTextInputClient>* v = (NSView<NSTextInputClient>*)view();
    // Japanese: the pre-edit shows, then the commit replaces it.
    [v setMarkedText:@"にほん" selectedRange:NSMakeRange(3, 0) replacementRange:NSMakeRange(NSNotFound, 0)];
    DIL_EXPECT_COMPARE(t.preedit_text(), std::string("にほん"));
    DIL_EXPECT(v.hasMarkedText);
    [v insertText:@"日本" replacementRange:NSMakeRange(NSNotFound, 0)];
    DIL_EXPECT_COMPARE(t.text(), std::string("日本"));
    DIL_EXPECT(t.preedit_text().empty() && !v.hasMarkedText);
    // The accent-hold popup and pinyin end the same way: a commit of what was chosen.
    [v setMarkedText:@"e" selectedRange:NSMakeRange(1, 0) replacementRange:NSMakeRange(NSNotFound, 0)];
    [v insertText:@"é" replacementRange:NSMakeRange(NSNotFound, 0)];
    DIL_EXPECT_COMPARE(t.text(), std::string("日本é"));
    const NSRange sel = v.selectedRange;
    DIL_EXPECT_COMPARE((int)sel.location, 3);
    dil::ime_hide(t);
}

DIL_TEST(MacFonts, coretext_fallback)
{
    DIL_VERIFY(dil::desktop::use_system_fonts(16.0f));
    // CJK and a symbol come from system fonts; an emoji (sbix) is never handed to stb_truetype (Q11).
    DIL_EXPECT(mac::fallback_face(U'中') != nullptr);
    DIL_EXPECT(mac::fallback_face(U'⌘') != nullptr);   // ⌘
    DIL_EXPECT(mac::system_face("monospace", 400, false) != nullptr);
    DIL_EXPECT(mac::system_face("No Such Family DIL", 400, false) == nullptr);
}

DIL_TEST(MacPlatform, pasteboard_keychain_look)
{
    display();
    const std::string before = mac::clipboard_get();
    mac::clipboard_set("dil macos test ✓");
    DIL_EXPECT_COMPARE(mac::clipboard_get(), std::string("dil macos test ✓"));
    mac::clipboard_set(before);

    dil::platform::set_app_id("org.dil.macostest");
    std::string sealed, back;
    DIL_VERIFY(dil::secret::macos_seal("k", "s3cret", sealed));
    DIL_EXPECT(sealed.compare(0, 4, "kc1:") == 0 && sealed.find("s3cret") == std::string::npos);
    DIL_EXPECT(dil::secret::macos_open("k", sealed, back) && back == "s3cret");
    DIL_EXPECT(!dil::secret::macos_open("other", sealed, back));

    const mac::Appearance a = mac::appearance();
    DIL_EXPECT((a.accent >> 24) == 0xFF);   // an accent colour, opaque
    DIL_EXPECT(!dil::platform::system_locale().empty());
}

DIL_TEST(MacAccessibility, roles)
{
    DIL_EXPECT_COMPARE(std::string(mac::ax::mac_role(dil::AccessibleRole::Button)), std::string("AXButton"));
    DIL_EXPECT_COMPARE(std::string(mac::ax::mac_role(dil::AccessibleRole::Switch)), std::string("AXCheckBox"));
    DIL_EXPECT_COMPARE(std::string(mac::ax::mac_role(dil::AccessibleRole::None)), std::string("AXGroup"));
}
