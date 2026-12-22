// Controls review PASS 15 (2026-10-08): orthogonality of sizes and UX across
// the text-box family and the rest, probed. Each check states the expected behaviour
// (Material sources) or the rule every style should keep. At review
// time every check failed; after the fixes this is the
// regression suite. See controls-1008c-probe.dil for the screen.
//
//   .\tests\regress\dtest-run.ps1 -Dir controls-1008c -Dil controls-1008c-probe.dil -Cpp controls_1008c_dtest.cpp
//   ... -Style material2   (the style-parity checks are gated on that style's metrics)
#include "controls-1008c-probe.dil.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"
#include "dil/runtime/dil_keycodes.h"

#include <math.h>
#include <stdlib.h>

#include <algorithm>
#include <string>

using dil::test::Screen;
using Probe = ui::ControlsProbe1008c;

namespace {

dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 420.0f;
    o.height = 1300.0f;
    o.scale  = 1.0f;   // px == dp
    return o;
}

std::string num(float v) { return std::to_string(v); }

const uint8_t* px(const dil::test::Bitmap& b, int x, int y)
{
    return &b.rgba[((size_t)y * b.w + x) * 4];
}

// The biggest channel difference between two RGB triples.
int diff3(const uint8_t* a, const uint8_t* b)
{
    int d = 0;
    for (int i = 0; i < 3; ++i)
        d = std::max(d, abs((int)a[i] - (int)b[i]));
    return d;
}

// How far apart two bitmaps' RGB are at one pixel (the biggest channel).
int px_diff(const dil::test::Bitmap& a, const dil::test::Bitmap& b, int x, int y)
{
    return diff3(px(a, x, y), px(b, x, y));
}

// Whether this build's Theme is the material2 one (the only style that
// insets a Button 6 dp for its shadow).
bool is_material2() { return fabsf(ui::Theme::buttonInset() - 6.0f) < 0.01f; }

std::string box(const dil::Rect& r)
{
    return num(r.x) + "," + num(r.y) + " " + num(r.w) + "x" + num(r.h);
}

} // namespace

// The three text boxes stand the same height. Material gives
// TextField, SpinBox and ComboBox one background, textFieldHeight (56), so
// a form's rows line up whichever box they hold. A TextField's floating
// label rides ABOVE its bounds (the model, chosen 2026-10-08); one written
// `topInset: f.labelOverhang` takes the overhang into its bounds instead
// (`topInset: clip ? placeholder.height / 2 : 0`, by hand: an instance
// cannot write `clip`).
DIL_TEST(ControlsPass15, text_boxes_stand_the_same_height)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::Rect tf  = s.find("#tf").rect();
    const dil::Rect tfc = s.find("#tfc").rect();
    const dil::Rect sb  = s.find("#sb").rect();
    const dil::Rect cb  = s.find("#cb").rect();
    const float over = (float)s->tfOverhang();   // the label's measured half
    const float top  = (float)s->tfTop();        // what a plain field takes in: nothing
    const float topc = (float)s->tfcTop();       // what the one written topInset takes in
    EXPECT2(top <= 0.01f, "a plain TextField keeps no label overhang in its bounds (topInset " + num(top) + ")");
    EXPECT2(fabsf(tf.h - ui::Theme::textFieldMinHeight()) <= 0.5f,
            "a TextField is " + num(tf.h) + " tall; textFieldMinHeight is " + num(ui::Theme::textFieldMinHeight()));
    EXPECT2(fabsf(sb.h - tf.h) <= 0.5f,
            "a SpinBox is " + num(sb.h) + " tall, a TextField " + num(tf.h) + "; the are both textFieldHeight");
    EXPECT2(fabsf(cb.h - tf.h) <= 0.5f,
            "a ComboBox is " + num(cb.h) + " tall, a TextField " + num(tf.h) + "; the are both textFieldHeight");
    if (ui::Theme::textFieldFloatingLabel())
    {
        EXPECT2(over > 0.5f, "a floating label has an overhang to take in (" + num(over) + ")");
        EXPECT2(fabsf(topc - over) <= 0.01f,
                "the field written topInset: labelOverhang takes the whole overhang in (" + num(topc) + " of " + num(over) + ")");
        EXPECT2(fabsf(tfc.h - (tf.h + topc)) <= 0.5f,
                "that field is " + num(tfc.h) + " tall: the plain one's " + num(tf.h) + " plus the overhang " + num(topc));
    }
    else
        EXPECT2(over <= 0.01f && topc <= 0.01f, "no floating label in this style: no overhang (" + num(over) + ")");
}

// A one-line TextArea is a TextField tall: TextArea implicitHeight is
// max(contentHeight + paddings, textFieldHeight) = 56, its one line where a
// field's sits (topPadding (56 - lineHeight) / 2).
DIL_TEST(ControlsPass15, one_line_text_area_is_a_text_field_tall)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::Rect tf = s.find("#tf").rect();
    const dil::Rect ta = s.find("#ta").rect();
    EXPECT2(fabsf(ta.h - tf.h) <= 1.0f,
            "a one-line TextArea is " + num(ta.h) + " tall; a TextField is " + num(tf.h) + " (expected: both textFieldHeight)");
    const float line = (float)s->lineH();
    const float want = fmaxf(ui::Theme::textFieldPaddingY(), (ui::Theme::textFieldMinHeight() - line) * 0.5f);
    EXPECT2(line > 4.0f, "a line of the editor's face measures (" + num(line) + ")");
    EXPECT2(fabsf((float)s->taTop() - want) <= 1.0f,
            "the area's first line sits " + num((float)s->taTop()) + " under its top; a field's line sits at " + num(want)
            + " (line " + num(line) + " in " + num(ui::Theme::textFieldMinHeight()) + ")");
}

// The user's sighting (material2): a SpinBox beside a TextField in a row
// was drawn TALLER than the field's box -- the field's bounds held its label
// overhang, the row stretched the SpinBox to them. expected: both 56, the
// floating label drawn past the field's top edge.
DIL_TEST(ControlsPass15, spin_box_beside_a_text_field_matches_its_box)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::Rect tf = s.find("#rtf").rect();
    const dil::Rect sb = s.find("#rsb").rect();
    const float over = (float)s->rtfTop();   // what the field takes into its bounds: nothing
    const float boxTop = tf.y + over;
    const float boxH   = tf.h - over;
    EXPECT2(fabsf(sb.h - boxH) <= 0.5f,
            "in a row the SpinBox is " + num(sb.h) + " tall beside a field box of " + num(boxH)
            + " (field bounds " + num(tf.h) + ", overhang " + num(over) + "): it draws both 56");
    EXPECT2(fabsf(sb.y - boxTop) <= 0.5f,
            "in a row the SpinBox's top is at " + num(sb.y) + ", the field's box top at " + num(boxTop)
            + ": the two outlines line up");
}

// (material2) SpinBox indicators: an Item the control's height at
// either end, whose Ripple is inset `spacing` (6) on all four sides with
// clipRadius 2 -- a 44 x 44 box with 2 dp corners on a 56 square. Pressed,
// a pixel 7 in from the square's right edge and 7 down from its top is
// inside the box (1.4 from the arc's centre, radius 2), and one 2 in from
// the edge on the middle row is outside it.
DIL_TEST(ControlsPass15, material2_spin_box_square_ripple_is_a_square)
{
    if (!is_material2()) { EXPECT2(true, "not the material2 style: skipped"); return; }
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::Rect sb = s.find("#sb").rect();
    dil::test::Bitmap before = s.grab();
    EXPECT2(before.ok(), "the screen grabs");

    // The up square: the trailing end, as tall as the control and as wide.
    const float sqL = sb.x + sb.w - sb.h;
    const float cx = sqL + sb.h * 0.5f;
    const float cy = sb.y + sb.h * 0.5f;
    s.press(0, cx, cy);
    s.frames(30);   // ~480 ms: the 280 ms grow is over
    dil::test::Bitmap during = s.grab();
    EXPECT2(during.ok(), "the pressed screen grabs");
    s.release(0, cx, cy);
    s.frames(40);

    // The change across the square, one character a pixel, on the row 7 down
    // from its top and on its middle row: '#' where the press tinted it.
    std::string top7, midrow;
    for (int x = (int)sqL; x < (int)(sb.x + sb.w); ++x)
    {
        top7   += px_diff(before, during, x, (int)sb.y + 7) >= 3 ? '#' : '.';
        midrow += px_diff(before, during, x, (int)cy) >= 3 ? '#' : '.';
    }
    // Beside the +'s bars (2 dp wide through the centre), not on them: the
    // glyph's near-opaque ink barely changes under a 6 % veil.
    const int mid = px_diff(before, during, (int)cx + 6, (int)cy + 6);
    EXPECT2(mid >= 3, "the square's middle is tinted under the finger (" + num((float)mid) + ")");
    const int corner = px_diff(before, during, (int)(sb.x + sb.w) - 7, (int)sb.y + 7);
    EXPECT2(corner >= 3,
            "the square's corner (7 in, 7 down) is tinted like the middle: changed by " + num((float)corner)
            + " where the middle changed by " + num((float)mid) + " -- the ripple is a 44 x 44 box with 2 dp corners"
            + " (row 7 down: " + top7 + ")");
    // ...and nothing at the very edge: the box is inset 6.
    const int edge = px_diff(before, during, (int)(sb.x + sb.w) - 2, (int)cy);
    EXPECT2(edge < 3,
            "the square's edge (2 in) is NOT tinted: changed by " + num((float)edge) + " -- the ripple is inset 6"
            + " (middle row: " + midrow + "; row 7 down: " + top7 + ")");
}

// (material2) Material ItemDelegate: padding 16, so a row's label
// starts 16 in (CheckDelegate and SwipeDelegate the same; MenuItem's 16 is
// Theme.menuItemPadding). Theme.delegatePadding.
DIL_TEST(ControlsPass15, material2_list_row_text_starts_sixteen_in)
{
    if (!is_material2()) { EXPECT2(true, "not the material2 style: skipped"); return; }
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::Rect row = s.find("#ld").rect();
    const dil::Rect t   = s.find("text:'Alpha'").rect();
    EXPECT2(fabsf((t.x - row.x) - 16.0f) <= 1.0f,
            "the row's text starts " + num(t.x - row.x) + " in; material2 ItemDelegate pads 16");
}

// (material2) Material ComboBox shows its text in a TextField whose
// leftPadding is textFieldHorizontalPadding (16), the same as a TextField's
// -- the two boxes' words line up in a form.
DIL_TEST(ControlsPass15, material2_combo_box_text_starts_sixteen_in)
{
    if (!is_material2()) { EXPECT2(true, "not the material2 style: skipped"); return; }
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::Rect cb = s.find("#cb").rect();
    const dil::Rect t  = s.find("text:'Small'").rect();
    EXPECT2(fabsf((t.x - cb.x) - ui::Theme::textFieldPaddingX()) <= 1.0f,
            "the combo box's text starts " + num(t.x - cb.x) + " in; a TextField's starts "
            + num(ui::Theme::textFieldPaddingX()) + " (expected: textFieldHorizontalPadding for both)");
}

// A RoundButton with a label wider than its circle grows into a pill: the reference's
// implicitWidth is max(buttonHeight + insets, contentWidth + padding * 2 +
// insets), and its background keeps `radius` (half the height).
DIL_TEST(ControlsPass15, round_button_grows_to_its_label)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::Rect rb = s.find("#rb").rect();
    const dil::Rect t  = s.find("text:'Settings'").rect();
    const float size = (float)s->rbSize();
    const float want = t.w + 2.0f * ui::Theme::roundButtonPadding() + 2.0f * ui::Theme::buttonInset();
    EXPECT2(fabsf(rb.w - fmaxf(size, want)) <= 1.5f,
            "the round button is " + num(rb.w) + " wide round a " + num(t.w) + " label (size " + num(size)
            + "): the is the label plus padding and insets, " + num(want));
    EXPECT2(fabsf(rb.h - size) <= 0.5f, "the round button stays " + num(size) + " tall (" + num(rb.h) + ")");
}

// (material2) Material Tumbler: its TumblerView is 60 x 200, five
// rows of 40.
DIL_TEST(ControlsPass15, material2_tumbler_is_two_hundred_tall)
{
    if (!is_material2()) { EXPECT2(true, "not the material2 style: skipped"); return; }
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::Rect t = s.find("#tum").rect();
    EXPECT2(fabsf(t.h - 200.0f) <= 1.0f, "the tumbler is " + num(t.h) + " tall; material2 Tumbler is 200");
    EXPECT2(fabsf(t.w - 60.0f) <= 1.0f, "the tumbler is " + num(t.w) + " wide; expected 60");
}

// A SpinBox is one tab stop: the indicators are plain Items inside the
// control, which alone takes focus. Tab from the control before it lands on
// the SpinBox, Up steps it there, Tab again lands on the editable SpinBox
// (one stop too, its field holding the focus), Up steps that one, and a
// last Tab leaves for the button after.
DIL_TEST(ControlsPass15, spin_box_is_one_tab_stop)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    s.call(&Probe::fn_focusBefore);
    s.frames(3);
    EXPECT2(s->beforeFocused(), "the button before the spin box has focus");

    s.key(dil::keys::Key_Tab);
    s.frames(3);
    EXPECT2(s->sbkFocused(), "one Tab from the button before lands on the SpinBox itself");
    s.key(dil::keys::Key_Up);
    s.frames(3);
    EXPECT_COMPARE((int)s->sbkValue(), 2);

    s.key(dil::keys::Key_Tab);
    s.frames(3);
    EXPECT2(s->sbeFocused(),
            std::string("a second Tab leaves the SpinBox for the editable one (plain spin box focused: ")
            + (s->sbkFocused() ? "yes" : "no") + ", button after: " + (s->afterFocused() ? "yes" : "no") + ")");
    s.key(dil::keys::Key_Up);
    s.frames(3);
    EXPECT_COMPARE((int)s->sbeValue(), 2);

    s.key(dil::keys::Key_Tab);
    s.frames(3);
    EXPECT2(s->afterFocused(),
            std::string("a third Tab leaves the editable SpinBox for the button after it (editable focused: ")
            + (s->sbeFocused() ? "yes" : "no") + ")");
}

// An editable SpinBox given focus by a screen (forceActiveFocus) types from
// its field and still steps on Up: the control's focus proxy is the field.
DIL_TEST(ControlsPass15, editable_spin_box_steps_from_its_field)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    s.call(&Probe::fn_focusEditable);
    s.frames(3);
    EXPECT2(s->sbeFocused(), "the editable SpinBox shows focus");
    s.key(dil::keys::Key_Up);
    s.frames(3);
    EXPECT_COMPARE((int)s->sbeValue(), 2);
    s.key(dil::keys::Key_Down);
    s.frames(3);
    EXPECT_COMPARE((int)s->sbeValue(), 1);
}

// (material2) Material ToolTip font is 14 medium
// (qquickmaterialtheme.cpp toolTipFont).
DIL_TEST(ControlsPass15, material2_tool_tip_type_is_fourteen)
{
    if (!is_material2()) { EXPECT2(true, "not the material2 style: skipped"); return; }
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    EXPECT2(fabsf((float)s->tipFontSize() - 14.0f) <= 0.01f,
            "the tip's type is " + num((float)s->tipFontSize()) + "; material2 tooltip font is 14 (medium)");
}

// ---- the nits 10-18 ---------------------------------------------------------

// (10) A centred field floats its label in the middle: the placeholder
// follows the text's effectiveHorizontalAlignment (and the outline's gap
// moves with it). The label's layout box is what `find` reports; its scale
// is about its own middle, so the box's centre is the drawn centre.
DIL_TEST(ControlsPass15, floating_label_follows_the_text_alignment)
{
    if (!ui::Theme::textFieldFloatingLabel()) { EXPECT2(true, "no floating label in this style: skipped"); return; }
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::Rect f = s.find("#tfm").rect();
    const dil::Rect l = s.find("text:'Mid'").rect();
    const float fc = f.x + f.w * 0.5f;
    const float lc = l.x + l.w * 0.5f;
    EXPECT2(fabsf(lc - fc) <= 2.0f,
            "the centred field's label is centred at " + num(lc) + "; the field's middle is " + num(fc)
            + " (label " + box(l) + ", field " + box(f) + ")");
}

// (12) A RadioButton lays out by the RING's box (Theme.radioIndicatorSize:
// material2's and M3's 20), not the check box's 18: its label starts
// padding + ring + spacing in (expected: 8 + 20 + 8 = 36).
DIL_TEST(ControlsPass15, radio_label_sits_after_the_ring)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::Rect r = s.find("#rbtn").rect();
    const dil::Rect t = s.find("text:'Ring'").rect();
    const float want = ui::Theme::indicatorPadding() + ui::Theme::radioIndicatorSize() + ui::Theme::indicatorSpacing();
    EXPECT2(fabsf((t.x - r.x) - want) <= 1.0f,
            "the radio's label starts " + num(t.x - r.x) + " in; padding + ring + spacing is " + num(want)
            + " (ring " + num(ui::Theme::radioIndicatorSize()) + ")");
}

// (14) A TabBar puts Theme.tabSpacing between its tabs (material2: 1).
DIL_TEST(ControlsPass15, tab_bar_spaces_its_tabs)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::Rect a = s.find("#tb1").rect();
    const dil::Rect b = s.find("#tb2").rect();
    EXPECT2(fabsf((b.x - (a.x + a.w)) - ui::Theme::tabSpacing()) <= 0.5f,
            "the second tab starts " + num(b.x - (a.x + a.w)) + " after the first; Theme.tabSpacing is "
            + num(ui::Theme::tabSpacing()));
    if (is_material2())
        EXPECT2(fabsf(ui::Theme::tabSpacing() - 1.0f) <= 0.01f, "material2's tabSpacing is the 1");
}

// (15, 16, 18) material2's small metrics: a Menu's margins 0, a GroupBox's
// title gap 6, a ToolButton's icon-to-label spacing 6.
DIL_TEST(ControlsPass15, material2_small_metrics)
{
    if (!is_material2()) { EXPECT2(true, "not the material2 style: skipped"); return; }
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    EXPECT2(fabsf((float)s->menuMargin()) <= 0.01f, "a Menu's margin is " + num((float)s->menuMargin()) + "; material2 Menu has margins 0");
    EXPECT2(fabsf((float)s->gbSpacing() - 6.0f) <= 0.01f, "a GroupBox's title gap is " + num((float)s->gbSpacing()) + "; expected 6");
    EXPECT2(fabsf((float)s->tbSpacing() - 6.0f) <= 0.01f, "a ToolButton's spacing is " + num((float)s->tbSpacing()) + "; expected 6");
}

// (17) the touch Slider: a press moves nothing, the release sets the value
// where the finger is (a tap jumps there).
DIL_TEST(ControlsPass15, slider_tap_moves_on_release_only)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::Rect r = s.find("#sl3").rect();
    const float px = r.x + r.w * 0.25f;
    const float py = r.y + r.h * 0.5f;
    s.press(0, px, py);
    s.frames(3);
    EXPECT2(fabsf((float)s->sl3Value() - 0.5f) <= 0.001f,
            "the press moved nothing: value " + num((float)s->sl3Value()));
    s.release(0, px, py);
    s.frames(3);
    const float pad = ui::Theme::sliderPadding(), h = ui::Theme::handleSize();
    const float room = r.w - h - 2.0f * pad;
    const float want = fminf(1.0f, fmaxf(0.0f, ((px - r.x) - h * 0.5f - pad) / room));
    EXPECT2(fabsf((float)s->sl3Value() - want) <= 0.03f,
            "the release set the value where the finger was: " + num((float)s->sl3Value()) + ", wanted " + num(want));
}

// (17) A finger that goes ACROSS a slider is the page's: the ScrollView the
// slider sits in scrolls, and the slider's value stays. the touch Slider
// keeps the grab only past the drag threshold along its own axis.
DIL_TEST(ControlsPass15, slider_lets_a_drag_across_it_scroll_the_page)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::Rect v = s.find("#svs").rect();
    const dil::Rect r = s.find("#sl2").rect();
    const float cx = r.x + r.w * 0.5f;
    const float cy = r.y + r.h * 0.5f;
    EXPECT2(cy > v.y && cy < v.y + v.h, "the slider is in view (" + box(r) + " in " + box(v) + ")");
    s.press(0, cx, cy);
    s.move(0, cx, cy - 12.0f);
    s.move(0, cx, cy - 30.0f);
    s.move(0, cx, cy - 60.0f);
    s.frames(5);
    EXPECT2((float)s->svsOffset() > 5.0f, "the view scrolled under the finger: offset " + num((float)s->svsOffset()));
    EXPECT2(fabsf((float)s->sl2Value() - 0.5f) <= 0.001f, "the slider's value stayed: " + num((float)s->sl2Value()));
    s.release(0, cx, cy - 60.0f);
    s.frames(5);
    EXPECT2(fabsf((float)s->sl2Value() - 0.5f) <= 0.001f, "...and stayed after the release: " + num((float)s->sl2Value()));
}

// (17) A tap on a Dial turns nothing: the Dial on a touch screen sets its
// value on release only when the drag threshold was passed.
DIL_TEST(ControlsPass15, dial_tap_turns_nothing)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::Rect r = s.find("#dl").rect();
    const float px = r.x + r.w * 0.2f;
    const float py = r.y + r.h * 0.8f;
    s.press(0, px, py);
    s.frames(3);
    s.release(0, px, py);
    s.frames(3);
    EXPECT2(fabsf((float)s->dlValue() - 0.5f) <= 0.001f, "a tap turned nothing: value " + num((float)s->dlValue()));
    // ...and a drag past the threshold does turn it.
    s.press(0, px, py);
    s.move(0, px + 8.0f, py - 8.0f);
    s.move(0, px + 20.0f, py - 30.0f);
    s.frames(3);
    s.release(0, px + 20.0f, py - 30.0f);
    s.frames(3);
    EXPECT2(fabsf((float)s->dlValue() - 0.5f) > 0.01f, "a drag turned it: value " + num((float)s->dlValue()));
}

// A pill-style Button given a height keeps a full round: Material
// Button is FullScale (radius = background height / 2), and M3's filled
// button is a pill (Theme.buttonFullRound).
DIL_TEST(ControlsPass15, pill_button_given_a_height_stays_a_pill)
{
    if (!ui::Theme::buttonFullRound()) { EXPECT2(true, "not a pill-button style: skipped"); return; }
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::Rect b = s.find("#pill").rect();
    const float bg = b.h - 2.0f * (float)s->pillInset();
    EXPECT2(fabsf((float)s->pillRadius() - bg * 0.5f) <= 0.5f,
            "a " + num(b.h) + "-tall button's corner radius is " + num((float)s->pillRadius())
            + "; a pill on its " + num(bg) + " background wants " + num(bg * 0.5f));
}
