// ColorPicker (the ColorDialog's body, inline) and ColorPickerPalette (a colour
// picked from swatches: the app's, or the "simple", "good", "lightgood" and
// "pastelgood" presets), 2026-11-18.
//
//   .\tests\controls-pick\color-picker-dtest.ps1
#include "color-picker-probe.dil.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"
#include "dil/runtime/dil_keycodes.h"
#include "dil/runtime/dil_popup.h"

#include <stdio.h>
#include <stdlib.h>

using dil::test::Screen;

namespace {

dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 900.0f;
    o.height = 700.0f;
    o.scale  = 1.0f;
    return o;
}

uint32_t rgb(int r, int g, int b)
{
    return dil::Color::rgba((uint8_t)r, (uint8_t)g, (uint8_t)b, 255).u32();
}

// Each channel within one step: the HSL round trip rounds.
bool near_rgb(dil::Color got, int r, int g, int b)
{
    const uint32_t v  = got.u32();
    const int      gr = (int)(v & 0xFF), gg = (int)((v >> 8) & 0xFF), gb = (int)((v >> 16) & 0xFF);
    const bool     ok = abs(gr - r) <= 1 && abs(gg - g) <= 1 && abs(gb - b) <= 1;
    if (!ok)
        printf("  got %d,%d,%d want %d,%d,%d\n", gr, gg, gb, r, g, b);
    return ok;
}

// The middle of a swatch of a palette at (ox, oy), `per` a row, 32 big, 8 apart
// (4 dp in from the palette's edge: +16 still lands inside, 4..36).
void tap_swatch(Screen<ui::ColorPickerProbe>& s, float ox, float oy, int per, int i)
{
    s.tap(ox + (float)(i % per) * 40.0f + 16.0f, oy + (float)(i / per) * 40.0f + 16.0f);
    s.frames(1);
}

} // namespace

DIL_TEST(ColorPicker, takes_the_colour_written_from_outside)
{
    Screen<ui::ColorPickerProbe> s(opts());
    s.frames(2);
    COMPARE(s->picked().u32(), rgb(255, 0, 0));
    VERIFY(s->pHue() < 0.001 || s->pHue() > 0.999);
    VERIFY(s->pSat() > 0.999);
    VERIFY(s->pLight() > 0.499 && s->pLight() < 0.501);
    COMPARE(s->pickerEdits(), 0);
    VERIFY(s->pickerH() > 200.0f);   // the square and the strips under it
}

DIL_TEST(ColorPicker, a_tap_on_the_square_picks_and_says_edited)
{
    Screen<ui::ColorPickerProbe> s(opts());
    s.frames(2);
    s.tap(150.0f, 112.0f);   // half way across, half way down (the square 12 in): s 0.5, l 0.5
    s.frames(1);
    VERIFY(near_rgb(s->picked(), 191, 64, 64));
    COMPARE(s->pickerEdits(), 1);
    // Written from outside again: taken, and not an edit.
    s.call(&ui::ColorPickerProbe::fn_setOutside);
    s.frames(1);
    COMPARE(s->picked().u32(), rgb(0, 255, 0));
    COMPARE(s->pickerEdits(), 1);
}

DIL_TEST(ColorDialog, built_on_the_picker_its_pick_reaches_a_binding)
{
    Screen<ui::ColorPickerProbe> s(opts());
    s.frames(2);
    COMPARE(s->dlgSel().u32(), rgb(0, 0, 255));
    s.call(&ui::ColorPickerProbe::fn_openDlg);
    s.settle();
    VERIFY(s->dlgOpen());
    // The dialog's square is the top of its ColorPicker (an overlay the
    // selectors do not walk): its middle is s 0.5, l 0.5, the hue of blue.
    ui::ColorPicker& p = s->dlg().picker();
    const dil::Rect  r = dil::test::Found(&p.root()).rect();   // px, and the scale is 1
    VERIFY(r.w > 100.0f);
    s.tap(r.x + r.w * 0.5f, r.y + 12.0f + (float)p.squareHeight() * 0.5f);   // the square is 12 dp in
    s.frames(1);
    VERIFY(near_rgb(s->dlgSel(), 64, 64, 191));
    s.call(&ui::ColorPickerProbe::fn_acceptDlg);
    s.settle();
    VERIFY(s->dlgAccepted());
    VERIFY(near_rgb(s->dlgSel(), 64, 64, 191));
}

DIL_TEST(ColorPickerPalette, presets_and_sizes)
{
    Screen<ui::ColorPickerProbe> s(opts());
    s.frames(2);
    COMPARE(s->goodCount(), 20);
    COMPARE(s->goodW(), 5 * 40.0f - 8.0f + 8.0f);   // + 4 dp a side for the rings
    COMPARE(s->goodH(), 4 * 40.0f - 8.0f + 8.0f);
    COMPARE(s->simpleCount(), 12);
    COMPARE(s->simpleW(), 12 * 40.0f - 8.0f + 8.0f);   // unsized: one row
    COMPARE(s->simpleH(), 40.0f);
    COMPARE(s->oddCount(), 20);                  // unknown preset: "good"
    COMPARE(s->oddW(), 20 * 24.0f - 4.0f + 8.0f);
    COMPARE(s->lightCount(), 20);
    COMPARE(s->pastelCount(), 20);
    COMPARE(s->pastelFirst().u32(), rgb(0xFF, 0xD6, 0xD2));
}

DIL_TEST(ColorPickerPalette, own_colours_wrap_at_the_width)
{
    Screen<ui::ColorPickerProbe> s(opts());
    s.frames(2);
    COMPARE(s->ownPerRow(), 5);       // (200 + 8) / 40
    COMPARE(s->ownH(), 80.0f);        // two rows, + 4 dp a side
    COMPARE(s->ownIndex(), 2);        // #2e7d32
    VERIFY(s->ownName() == "#C62828");
    tap_swatch(s, 400.0f, 220.0f, 5, 6);   // second row, #ffeb3b
    COMPARE(s->ownIndex(), 6);
}

DIL_TEST(ColorPickerPalette, a_tap_picks_once)
{
    Screen<ui::ColorPickerProbe> s(opts());
    s.frames(2);
    COMPARE(s->goodIndex(), -1);
    tap_swatch(s, 400.0f, 20.0f, 5, 10);   // Blue
    COMPARE(s->goodSel().u32(), rgb(0x35, 0x6D, 0xDC));
    COMPARE(s->goodIndex(), 10);
    COMPARE(s->goodEdits(), 1);
    tap_swatch(s, 400.0f, 20.0f, 5, 10);   // the same again: nothing new
    COMPARE(s->goodEdits(), 1);
    tap_swatch(s, 400.0f, 20.0f, 5, 0);
    COMPARE(s->goodIndex(), 0);
    COMPARE(s->goodEdits(), 2);
    s.call(&ui::ColorPickerProbe::fn_writeGood);   // from outside: no edit
    s.frames(1);
    COMPARE(s->goodIndex(), 10);
    COMPARE(s->goodEdits(), 2);
    s.tap(400.0f + 40.0f, 20.0f + 40.0f);   // the gap between swatches (4 dp in: 36..44)
    s.frames(1);
    COMPARE(s->goodIndex(), 10);
    // ...but a press just beside a swatch (2 dp off it, short of the gap's
    // middle) is that swatch's.
    s.tap(400.0f + 38.0f, 20.0f + 20.0f);
    s.frames(1);
    COMPARE(s->goodIndex(), 0);
}

DIL_TEST(ColorPickerPalette, arrow_keys_pick_like_a_radio_group)
{
    Screen<ui::ColorPickerProbe> s(opts());
    s.frames(2);
    s.call(&ui::ColorPickerProbe::fn_focusGood);
    s.frames(1);
    s.key(dil::keys::Key_Right);   // from the first (none picked) to the second
    COMPARE(s->goodIndex(), 1);
    s.key(dil::keys::Key_Down);
    COMPARE(s->goodIndex(), 6);
    s.key(dil::keys::Key_Left);
    COMPARE(s->goodIndex(), 5);
    COMPARE(s->goodEdits(), 3);
    s.key(dil::keys::Key_Up);
    s.key(dil::keys::Key_Up);      // past the top: not taken, nothing moves
    COMPARE(s->goodIndex(), 0);
    COMPARE(s->goodEdits(), 4);
}

DIL_TEST(ColorPickerPalette, custom_swatch)
{
    Screen<ui::ColorPickerProbe> s(opts());
    s.frames(2);
    COMPARE(s->custCells(), 13);
    COMPARE(s->custH(), 4 * 40.0f - 8.0f + 8.0f);
    COMPARE(s->custIndex(), -1);   // #123456 is none of them
    VERIFY(!dil::popup_any_open());
    tap_swatch(s, 400.0f, 420.0f, 4, 12);   // the "+": opens the dialog, picks nothing
    COMPARE(s->custIndex(), -1);
    s.frames(2);
    // The dialog, made only for a palette with the swatch, opens when asked
    // (review 2026-11-20: built inside `if control.allowCustom`).
    VERIFY(dil::popup_any_open());
    dil::popup_close_top();
    s.frames(2);
    s.call(&ui::ColorPickerProbe::fn_custAccept);   // as the dialog's OK leaves it
    s.frames(1);
    COMPARE(s->custIndex(), 12);
}

// allowCustom switched on in the handler that calls openCustom(): the dialog,
// made after the request, opens all the same (review 2026-11-20c).
DIL_TEST(ColorPickerPalette, custom_dialog_opens_when_allowed_in_the_same_handler)
{
    Screen<ui::ColorPickerProbe> s(opts());
    s.frames(2);
    VERIFY(!dil::popup_any_open());
    s.call(&ui::ColorPickerProbe::fn_lateOpen);
    s.frames(4);
    VERIFY(dil::popup_any_open());
    dil::popup_close_top();
    s.frames(2);
}

DIL_TEST(ColorPickerPalette, leading_and_trailing_colours_around_a_preset)
{
    Screen<ui::ColorPickerProbe> s(opts());
    s.frames(2);
    COMPARE(s->leadCount(), 15);    // 2 + simple's 12 + 1
    COMPARE(s->leadCells(), 16);    // and the "+"
    COMPARE(s->leadFirst().u32(), dil::Color::rgba(0, 0, 0, 0).u32());
    COMPARE(s->leadLast().u32(), rgb(0x12, 0x34, 0x56));
    VERIFY(s->leadName0() == "Transparent");
    VERIFY(s->leadName1() == "White");
    VERIFY(s->leadName2() == "White");     // simple's own first
    VERIFY(s->leadName14() == "#123456");
}

DIL_TEST(ColorPickerPalette, transparent_is_a_colour_and_has_selection_ticks_none)
{
    Screen<ui::ColorPickerProbe> s(opts());
    s.frames(2);
    // selectedColor is transparent, a shown swatch, but hasSelection is false.
    VERIFY(!s->leadHas());
    COMPARE(s->leadIndex(), -1);
    VERIFY(!s->leadCustom());        // a transparent customColor is no custom one
    tap_swatch(s, 650.0f, 20.0f, 5, 1);   // White
    COMPARE(s->leadIndex(), 1);
    VERIFY(s->leadHas());
    COMPARE(s->leadEdits(), 1);
    tap_swatch(s, 650.0f, 20.0f, 5, 0);   // Transparent: picked like any colour
    COMPARE(s->leadIndex(), 0);
    COMPARE(s->leadSel().u32(), dil::Color::rgba(0, 0, 0, 0).u32());
    COMPARE(s->leadEdits(), 2);
    tap_swatch(s, 650.0f, 20.0f, 5, 0);   // again: nothing new
    COMPARE(s->leadEdits(), 2);
    s.call(&ui::ColorPickerProbe::fn_leadTransparentCustom);   // said to hold one
    s.frames(1);
    VERIFY(s->leadCustom());
}

// The menu's swatch i: the menu opens under the button (650, 300, 32 tall) by
// 4, with 12 of padding; 5 a row, 32 big, 8 apart.
static void tap_menu_swatch(Screen<ui::ColorPickerProbe>& s, int i)
{
    s.tap(650.0f + 12.0f + (float)(i % 5) * 40.0f + 16.0f, 344.0f + 12.0f + (float)(i / 5) * 40.0f + 16.0f);
    s.settle();
}

DIL_TEST(ColorPickerPalette, menu_is_the_default_a_tap_picks_and_closes)
{
    Screen<ui::ColorPickerProbe> s(opts());
    s.frames(2);
    COMPARE(s->menuH(), 40.0f);   // the style's buttons' height (material: 40); it was a fixed 32
    COMPARE(s->menuPerRow(), 5);
    VERIFY(!s->menuOpen());
    COMPARE(s->menuIndex(), -1);
    s.tap(670.0f, 316.0f);   // the button
    s.settle();
    VERIFY(s->menuOpen());
    tap_menu_swatch(s, 3);   // Red
    VERIFY(!s->menuOpen());
    COMPARE(s->menuSel().u32(), rgb(255, 0, 0));
    COMPARE(s->menuIndex(), 3);
    COMPARE(s->menuEdits(), 1);
    // Open again and press outside: closed, nothing picked.
    s.tap(670.0f, 316.0f);
    s.settle();
    VERIFY(s->menuOpen());
    s.tap(880.0f, 680.0f);
    s.settle();
    VERIFY(!s->menuOpen());
    COMPARE(s->menuEdits(), 1);
}

DIL_TEST(ColorPickerPalette, menu_keys_move_then_return_picks)
{
    Screen<ui::ColorPickerProbe> s(opts());
    s.frames(2);
    s.call(&ui::ColorPickerProbe::fn_focusMenu);
    s.frames(1);
    s.key(dil::keys::Key_Down);   // opens it, on the first
    s.settle();
    VERIFY(s->menuOpen());
    s.key(dil::keys::Key_Right);
    s.key(dil::keys::Key_Down);   // moves only
    COMPARE(s->menuEdits(), 0);
    COMPARE(s->menuIndex(), -1);
    s.key(dil::keys::Key_Return); // 1 + 5: Cyan
    s.settle();
    VERIFY(!s->menuOpen());
    COMPARE(s->menuIndex(), 6);
    COMPARE(s->menuEdits(), 1);
    s.key(dil::keys::Key_Space);  // opens again
    s.settle();
    VERIFY(s->menuOpen());
    s.key(dil::keys::Key_Left);
    s.key(dil::keys::Key_Escape); // closes, as it was
    s.settle();
    VERIFY(!s->menuOpen());
    COMPARE(s->menuIndex(), 6);
    COMPARE(s->menuEdits(), 1);
}
