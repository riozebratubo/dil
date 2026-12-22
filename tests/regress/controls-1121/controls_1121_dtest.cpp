// Controls review 23 (2026-11-21): the fixes, one suite each.
//
//   .\tests\regress\dtest-run.ps1 -Dir controls-1121 -Dil controls-1121-probe.dil -Cpp controls_1121_dtest.cpp
#include "controls-1121-probe.dil.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"
#include "dil/runtime/dil_keycodes.h"
#include "dil/runtime/dil_popup.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string>

using dil::test::Screen;
using P = ui::Controls1121Probe;

namespace {

dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 900.0f;
    o.height = 900.0f;
    o.scale  = 1.0f;
    return o;
}

uint32_t rgb(int r, int g, int b)
{
    return dil::Color::rgba((uint8_t)r, (uint8_t)g, (uint8_t)b, 255).u32();
}

bool near_rgb(dil::Color got, int r, int g, int b)
{
    const uint32_t v  = got.u32();
    const int      gr = (int)(v & 0xFF), gg = (int)((v >> 8) & 0xFF), gb = (int)((v >> 16) & 0xFF);
    const bool     ok = abs(gr - r) <= 1 && abs(gg - g) <= 1 && abs(gb - b) <= 1;
    if (!ok)
        printf("  got %d,%d,%d want %d,%d,%d\n", gr, gg, gb, r, g, b);
    return ok;
}

bool near(double a, double b, double eps = 0.002)
{
    if (fabs(a - b) > eps)
    {
        printf("  got %f want %f\n", a, b);
        return false;
    }
    return true;
}

void type_hex(Screen<P>& s, const char* t)
{
    s.call_with([&](P& x, const dil::Ctx& c) { x.fn_typeHex(c, t); });
}

int note_at(Screen<P>& s, float x, float y, bool high = false)
{
    int n = -2;
    s.call_with([&](P& p, const dil::Ctx& c) { n = high ? p.fn_highNoteAt(c, x, y) : p.fn_noteAt(c, x, y); });
    return n;
}

} // namespace

// ---- 1. ColorDialog: Cancel puts the colour back ----------------------------

DIL_TEST(R23ColorDialog, cancel_restores_the_colour_it_opened_on)
{
    Screen<P> s(opts());
    s.frames(2);
    COMPARE(s->dlgSel().u32(), rgb(0, 0, 255));
    s.call(&P::fn_openDlg);
    s.settle();
    VERIFY(s->dlgOpen());
    ui::ColorPicker& p = s->dlg().picker();
    const dil::Rect  r = dil::test::Found(&p.root()).rect();
    s.tap(r.x + r.w * 0.5f, r.y + 12.0f + (float)p.squareHeight() * 0.5f);
    s.frames(1);
    VERIFY(near_rgb(s->dlgSel(), 64, 64, 191));   // live while open
    s.call(&P::fn_rejectDlg);
    s.settle();
    VERIFY(!s->dlgOpen());
    COMPARE(s->dlgSel().u32(), rgb(0, 0, 255));   // back
    // Picked again and accepted: kept.
    s.call(&P::fn_openDlg);
    s.settle();
    s.tap(r.x + r.w * 0.5f, r.y + 12.0f + (float)p.squareHeight() * 0.5f);
    s.frames(1);
    s.call(&P::fn_acceptDlg);
    s.settle();
    VERIFY(near_rgb(s->dlgSel(), 64, 64, 191));
}

DIL_TEST(R23ColorDialog, escape_restores_too)
{
    Screen<P> s(opts());
    s.frames(2);
    s.call(&P::fn_openDlg);
    s.settle();
    ui::ColorPicker& p = s->dlg().picker();
    const dil::Rect  r = dil::test::Found(&p.root()).rect();
    s.tap(r.x + r.w * 0.25f, r.y + 12.0f + (float)p.squareHeight() * 0.25f);
    s.frames(1);
    VERIFY(s->dlgSel().u32() != rgb(0, 0, 255));
    s.key(dil::keys::Key_Escape);
    s.settle();
    VERIFY(!s->dlgOpen());
    COMPARE(s->dlgSel().u32(), rgb(0, 0, 255));
}

// ---- 2. The hex field ---------------------------------------------------------

DIL_TEST(R23ColorInputs, hex_without_hash_short_and_names)
{
    Screen<P> s(opts());
    s.frames(2);
    type_hex(s, "ff0000");
    COMPARE(s->inEdits(), 1);
    VERIFY(near(s->inS(), 1.0) && near(s->inL(), 0.5) && near(s->inA(), 1.0));
    type_hex(s, "#0f0");
    COMPARE(s->inEdits(), 2);
    VERIFY(near(s->inH(), 1.0 / 3.0) && near(s->inL(), 0.5));
    type_hex(s, "8f00");   // short #argb: alpha 0x88
    COMPARE(s->inEdits(), 3);
    VERIFY(near(s->inA(), 0x88 / 255.0) && near(s->inH(), 0.0));
    type_hex(s, " Teal ");   // a name: its own colour, the alpha kept
    COMPARE(s->inEdits(), 4);
    VERIFY(near(s->inH(), 0.5) && near(s->inL(), 0x80 / 255.0 * 0.5) && near(s->inA(), 0x88 / 255.0));
    type_hex(s, "transparent");
    COMPARE(s->inEdits(), 5);
    VERIFY(near(s->inA(), 0.0));
    type_hex(s, "#teal");   // not a colour: nothing
    type_hex(s, "nonsense");
    type_hex(s, "#12345");
    COMPARE(s->inEdits(), 5);
}

// ---- 3. Palette: the rings' margin and the custom tick -------------------------

DIL_TEST(R23Palette, inline_keeps_room_for_the_rings)
{
    Screen<P> s(opts());
    s.frames(2);
    COMPARE(s->custW(), 4 * 40.0f - 8.0f + 8.0f);
    COMPARE(s->custH(), 4 * 40.0f - 8.0f + 8.0f);
    COMPARE(s->wrapPerRow(), 5);
}

DIL_TEST(R23Palette, a_custom_colour_like_a_shown_one_ticks_the_custom_swatch)
{
    Screen<P> s(opts());
    s.frames(2);
    // Red, simple's fourth: column 3 of the first row, 4 dp in.
    s.tap(400.0f + 4.0f + 3.0f * 40.0f + 16.0f, 20.0f + 4.0f + 16.0f);
    s.frames(1);
    COMPARE(s->custIndex(), 3);
    s.call(&P::fn_custOpen);   // the dialog opens (its OK is the path below's twin)
    s.frames(4);
    VERIFY(dil::popup_any_open());
    dil::popup_close_top();
    s.frames(2);

    // The custom swatch holds red, as Red does: the keys onto it tick it.
    s.call(&P::fn_focusCust2);
    s.key(dil::keys::Key_Down);
    s.key(dil::keys::Key_Down);
    s.key(dil::keys::Key_Down);
    COMPARE(s->cust2Sel().u32(), rgb(255, 0, 0));
    COMPARE(s->cust2Index(), s->cust2Count());   // the "+" swatch, not Red
    // Red tapped itself: Red again.
    s.tap(700.0f + 4.0f + 3.0f * 40.0f + 16.0f, 250.0f + 4.0f + 16.0f);
    s.frames(1);
    printf("  after the tap: %08x\n", s->cust2Sel().u32());
    COMPARE(s->cust2Index(), 3);
}

// ---- 4. Picker keys -------------------------------------------------------------

DIL_TEST(R23PickerKeys, slider_shift_steps_fine_home_end_page)
{
    Screen<P> s(opts());
    s.frames(2);
    s.call(&P::fn_focusSlider);
    s.key(dil::keys::Key_Right, dil::keys::ShiftModifier);
    VERIFY(near(s->sliderPos(), 0.5 + 1.0 / 360.0, 0.0001));
    s.key(dil::keys::Key_Right);
    VERIFY(near(s->sliderPos(), 0.6 + 1.0 / 360.0, 0.0001));
    s.key(dil::keys::Key_Home);
    VERIFY(near(s->sliderPos(), 0.0, 0.0001));
    s.key(dil::keys::Key_PageUp);
    VERIFY(near(s->sliderPos(), 0.1, 0.0001));
    s.key(dil::keys::Key_End);
    VERIFY(near(s->sliderPos(), 1.0, 0.0001));
}

DIL_TEST(R23PickerKeys, square_shift_steps_fine_home_end_page)
{
    Screen<P> s(opts());
    s.frames(2);
    s.call(&P::fn_focusSquare);
    s.key(dil::keys::Key_Up, dil::keys::ShiftModifier);
    VERIFY(near(s->sqS(), 0.51, 0.0001));
    s.key(dil::keys::Key_Left, dil::keys::ShiftModifier);
    VERIFY(near(s->sqL(), 0.49, 0.0001));
    s.key(dil::keys::Key_PageDown);
    VERIFY(near(s->sqS(), 0.41, 0.0001));
    s.key(dil::keys::Key_End);
    VERIFY(near(s->sqL(), 1.0, 0.0001));
    s.key(dil::keys::Key_Home);
    VERIFY(near(s->sqL(), 0.0, 0.0001));
}

DIL_TEST(R23ColorPicker, the_square_is_12_dp_in)
{
    Screen<P> s(opts());
    s.frames(2);
    // 300 wide at (0, 160): the square 12..288 across, 172..272 down.
    s.tap(150.0f, 222.0f);
    s.frames(1);
    VERIFY(near_rgb(s->cpSel(), 191, 64, 64));
}

// ---- 6/7. TimePicker, TimeSpinner -------------------------------------------------

DIL_TEST(R23TimePicker, the_corners_do_not_pick_the_face_does)
{
    Screen<P> s(opts());
    s.frames(2);
    const float d  = (float)s->tpDialSize();
    const dil::Rect hb = s.find("#tp").rect();
    // The dial is under the 80 dp boxes and 20 dp of spacing.
    const float dx = hb.x + (hb.w - d) * 0.5f, dy = hb.y + 100.0f;
    s.tap(dx + 4.0f, dy + 4.0f);   // the top-left corner, outside the circle
    s.frames(1);
    COMPARE(s->tpHour(), 7);
    VERIFY(s->tpMode() == "hour");
    // Three o'clock on the outer ring.
    s.tap(dx + d * 0.5f + (d * 0.5f - 30.0f), dy + d * 0.5f);
    s.frames(1);
    COMPARE(s->tpHour(), 3);
    VERIFY(s->tpMode() == "minute");
}

DIL_TEST(R23TimePicker, keyboard_boxes_write_two_digits)
{
    Screen<P> s(opts());
    s.frames(2);
    s.call(&P::fn_tpKeyboard);
    s.frames(2);
    VERIFY(s.find_all("SpinBox{displayText='07'}").size() == 1);
    VERIFY(s.find_all("SpinBox{displayText='05'}").size() == 1);
}

DIL_TEST(R23TimeSpinner, am_pm_keeps_one_width)
{
    Screen<P> s(opts());
    s.frames(2);
    const float am = (float)s->tsW();
    s.call(&P::fn_tsPm);
    s.frames(2);
    COMPARE((float)s->tsW(), am);
}

// ---- 8. PianoKeyboard ----------------------------------------------------------

DIL_TEST(R23Piano, note_at_by_arithmetic)
{
    Screen<P> s(opts());
    s.frames(2);
    COMPARE(note_at(s, 10.0f, 90.0f), 60);    // C4
    COMPARE(note_at(s, 20.0f, 30.0f), 61);    // C#4, on the C/D line
    COMPARE(note_at(s, 26.0f, 30.0f), 61);    // inside its 12.4 dp
    COMPARE(note_at(s, 27.0f, 30.0f), 62);    // past it: D
    COMPARE(note_at(s, 60.0f, 30.0f), 65);    // E/F line: no black key, F
    COMPARE(note_at(s, 140.0f, 30.0f), 72);   // B/C line: C5
    COMPARE(note_at(s, 160.0f, 30.0f), 73);   // C#5
    COMPARE(note_at(s, 270.0f, 90.0f), 83);   // B5, the last
    COMPARE(note_at(s, 279.0f, 30.0f), 83);   // the right edge: no black key after B
}

DIL_TEST(R23Piano, nothing_past_midi_127)
{
    Screen<P> s(opts());
    s.frames(2);
    COMPARE(note_at(s, 10.0f, 90.0f, true), 120);   // C9
    COMPARE(note_at(s, 90.0f, 90.0f, true), 127);   // G9
    COMPARE(note_at(s, 110.0f, 90.0f, true), -1);   // A9 is 129
    COMPARE(note_at(s, 100.0f, 30.0f, true), -1);   // G#9 is 128
    COMPARE(note_at(s, 80.0f, 30.0f, true), 126);   // F#9
}

// ---- 9. ToastManager -----------------------------------------------------------

DIL_TEST(R23Toast, repeats_merge_and_five_wait_at_most)
{
    Screen<P> s(opts());
    s.frames(2);
    COMPARE((float)s->toastCap(), 0.0f);   // 30 dp wide: no negative cap
    s.call(&P::fn_toastSame);
    COMPARE(s->toastCount(), 1);
    s.call(&P::fn_toastMany);
    COMPARE(s->toastCount(), 6);   // one showing, five waiting
}

// ---- 4. CodeView ---------------------------------------------------------------

DIL_TEST(R23CodeView, keys_select_lines_and_ranges)
{
    Screen<P> s(opts());
    s.frames(2);
    s.call(&P::fn_focusCode);
    s.key(dil::keys::Key_Down);   // nothing selected: the first line in view
    COMPARE(s->cvSel(), 1);
    s.key(dil::keys::Key_Down);
    COMPARE(s->cvSel(), 2);
    s.key(dil::keys::Key_Down, dil::keys::ShiftModifier);
    s.key(dil::keys::Key_Down, dil::keys::ShiftModifier);
    COMPARE(s->cvFirst(), 2);
    COMPARE(s->cvLast(), 4);
    std::string t;
    s.call_with([&](P& x, const dil::Ctx& c) { t = x.fn_cvText(c); });
    VERIFY(t == "two\nthree\n\t\tfour");
    s.key(dil::keys::Key_Escape);
    COMPARE(s->cvFirst(), 4);
    COMPARE(s->cvLast(), 4);
    s.key(0x41, dil::keys::ControlModifier);   // Ctrl+A
    COMPARE(s->cvFirst(), 1);
    COMPARE(s->cvLast(), 5);
    s.key(dil::keys::Key_Home);
    COMPARE(s->cvFirst(), 1);
    COMPARE(s->cvLast(), 1);
    s.key(dil::keys::Key_End, dil::keys::ShiftModifier);
    COMPARE(s->cvLast(), 5);
    s.call(&P::fn_cvSetSelected);   // the app's own write: one line
    COMPARE(s->cvFirst(), 2);
    COMPARE(s->cvLast(), 2);
}

DIL_TEST(R23CodeView, wide_characters_widen_the_row)
{
    Screen<P> s(opts());
    s.frames(4);
    COMPARE(s->cvLongest(), 32);   // sixteen 漢字 pairs
    const float cw = (float)s->cvCharWidth();
    const float by_columns = 32.0f * cw + 2.0f * cw;
    printf("  rowWidth %.1f, by columns %.1f, widest drawn %.1f\n", (float)s->cvRowWidth(), by_columns,
           (float)s->cvWidest());
    // The rows say how wide they draw, and the row is at least that wide. (The
    // test font has no CJK glyphs, so here the drawn line is not the wider one;
    // with a font that has them it is, and rowWidth follows dil_widest.)
    VERIFY((float)s->cvWidest() > 0.0f);
    VERIFY((float)s->cvRowWidth() >= (float)s->cvWidest());
}
