// Controls review PASS 14 (2026-10-08): geometry and UX findings probed.
// Each check states the expected behaviour (Material sources) or the style's
// own stated geometry; a failure is a finding, not a regression.
// See controls-1008b-probe.dil for the screen.
//
//   .\tests\regress\dtest-run.ps1 -Dir controls-1008b -Dil controls-1008b-probe.dil -Cpp controls_1008b_dtest.cpp
//   ... -Style material2   (the style-parity checks are gated on that style's metrics)
#include "controls-1008b-probe.dil.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <math.h>
#include <stdlib.h>

#include <algorithm>
#include <string>

using dil::test::Screen;
using Probe = ui::ControlsProbe1008b;

namespace {

dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 420.0f;
    o.height = 900.0f;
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

std::string rgb(const dil::test::Bitmap& b, int x, int y)
{
    const uint8_t* p = px(b, x, y);
    return std::to_string(p[0]) + "," + std::to_string(p[1]) + "," + std::to_string(p[2]);
}

// The first and last pixel along row y in [x0, x1) that differ from the
// reference pixel by more than `tol` in some channel; -1 when none does.
struct Span { int first = -1; int last = -1; int width() const { return first < 0 ? 0 : last - first + 1; } };

Span span_row(const dil::test::Bitmap& b, int y, int x0, int x1, const uint8_t* ref, int tol)
{
    Span s;
    for (int x = std::max(0, x0); x < std::min(x1, (int)b.w); ++x)
        if (diff3(px(b, x, y), ref) > tol)
        {
            if (s.first < 0) s.first = x;
            s.last = x;
        }
    return s;
}

Span span_col(const dil::test::Bitmap& b, int x, int y0, int y1, const uint8_t* ref, int tol)
{
    Span s;
    for (int y = std::max(0, y0); y < std::min(y1, (int)b.h); ++y)
        if (diff3(px(b, x, y), ref) > tol)
        {
            if (s.first < 0) s.first = y;
            s.last = y;
        }
    return s;
}

// The longest contiguous run along row y in [x0, x1) of pixels that differ
// from the reference by more than `tol`.
struct Run { int start = -1; int len = 0; };

Run longest_run_row(const dil::test::Bitmap& b, int y, int x0, int x1, const uint8_t* ref, int tol)
{
    Run best, cur;
    for (int x = std::max(0, x0); x < std::min(x1, (int)b.w); ++x)
    {
        if (diff3(px(b, x, y), ref) > tol)
        {
            if (cur.len == 0) cur.start = x;
            ++cur.len;
            if (cur.len > best.len) best = cur;
        }
        else
            cur = Run{};
    }
    return best;
}

// The row y from x0 to x1 as one character a pixel: '.' where it matches the
// reference within `tol`, '#' where it does not -- for a failure message.
std::string row_map(const dil::test::Bitmap& b, int y, int x0, int x1, const uint8_t* ref, int tol)
{
    std::string m;
    for (int x = std::max(0, x0); x < std::min(x1, (int)b.w); ++x)
        m += diff3(px(b, x, y), ref) > tol ? '#' : '.';
    return m;
}

// A Theme colour as RGB bytes (dil::Color packs r in the low byte).
void theme_rgb(dil::Color c, uint8_t out[3])
{
    const uint32_t v = c.u32();
    out[0] = (uint8_t)(v & 0xFFu);
    out[1] = (uint8_t)((v >> 8) & 0xFFu);
    out[2] = (uint8_t)((v >> 16) & 0xFFu);
}

// Whether this build's Theme is the material2 one (the only style that
// insets a Button 6 dp for its shadow).
bool is_material2() { return fabsf(ui::Theme::buttonInset() - 6.0f) < 0.01f; }

} // namespace

// A RadioButton's ring: its outer edge is the indicator box, so the ring is
// Theme.indicatorSize across (material's own 18; Material ring is 20).
// The ring Rectangle is inset by half its stroke on the assumption that a
// border is centred on the frame's edge -- but borders are drawn inside
// since pass 9, so the ring lost a stroke (2 dp) of diameter.
DIL_TEST(ControlsPass14, radio_ring_is_the_indicator_size)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::Rect r = s.find("#rb").rect();
    const float ind = ui::Theme::indicatorSize();
    const float pad = ui::Theme::indicatorPadding();   // RadioButton.leftPadding
    dil::test::Bitmap shot = s.grab();
    EXPECT2(shot.ok(), "the screen grabs");

    const int cy = (int)(r.y + r.h * 0.5f);
    const int x0 = (int)r.x;
    const uint8_t* bg = px(shot, x0 + 1, cy);   // inside the control, left of the ring
    const Span sp = span_row(shot, cy, x0, (int)(r.x + pad + ind + 6.0f), bg, 24);
    EXPECT2(sp.first >= 0, "a ring is drawn on the centre row (rect " + num(r.x) + "," + num(r.y) + " " + num(r.w) + "x" + num(r.h)
            + "; row " + num((float)cy) + ": " + row_map(shot, cy, x0, x0 + 60, bg, 24)
            + "; bg " + rgb(shot, x0 + 1, cy) + ", at +24 " + rgb(shot, x0 + 24, cy) + ")");
    EXPECT2(sp.width() >= ind - 0.5f,
            "the ring spans " + num((float)sp.width()) + " px across; indicatorSize is " + num(ind)
            + " (ring from " + num((float)(sp.first - x0)) + " to " + num((float)(sp.last - x0)) + ", pad " + num(pad) + ")");

    const int cx = (int)(r.x + pad + ind * 0.5f);
    const uint8_t* bgv = px(shot, cx, (int)r.y + 1);
    const Span sv = span_col(shot, cx, (int)r.y, (int)(r.y + r.h), bgv, 24);
    EXPECT2(sv.width() >= ind - 0.5f,
            "the ring spans " + num((float)sv.width()) + " px down; indicatorSize is " + num(ind));
}

// Material CheckBox: padding 8, so the box's left edge is 8 dp in
// DIL centres the box in a
// touch target instead: (48 - 18) / 2 = 15.
DIL_TEST(ControlsPass14, material2_check_box_box_sits_at_padding_eight)
{
    if (!is_material2()) { EXPECT2(true, "not the material2 style: skipped"); return; }
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::Rect r = s.find("#cb").rect();
    dil::test::Bitmap shot = s.grab();
    EXPECT2(shot.ok(), "the screen grabs");
    const int cy = (int)(r.y + r.h * 0.5f);
    const int x0 = (int)r.x;
    const uint8_t* bg = px(shot, x0 + 1, cy);
    const Span sp = span_row(shot, cy, x0, x0 + 40, bg, 24);
    EXPECT2(sp.first >= 0, "a box is drawn on the centre row (rect " + num(r.x) + "," + num(r.y) + " " + num(r.w) + "x" + num(r.h)
            + "; row " + num((float)cy) + ": " + row_map(shot, cy, x0, x0 + 60, bg, 24)
            + "; bg " + rgb(shot, x0 + 1, cy) + ")");
    EXPECT2(fabsf((float)(sp.first - x0) - 8.0f) <= 1.0f,
            "the box starts " + num((float)(sp.first - x0)) + " dp in; material2 CheckBox pads 8");
}

// An M3 switch (52 x 32): the thumb is 16 dp off and 24 dp on -- the reference's
// A switch's thumb is 16 and
// switchCheckedHandleHeight 24 (28 while pressed). Measured on the row
// through the track's middle, as the longest run of pixels that are not the
// track's colour (the 2 dp outline at the pill's ends is a shorter run).
DIL_TEST(ControlsPass14, m3_switch_thumb_is_16_off_and_24_on)
{
    if (fabsf(ui::Theme::switchWidth() - 52.0f) > 0.01f || fabsf(ui::Theme::switchHeight() - 32.0f) > 0.01f)
    {
        EXPECT2(true, "not an M3 52 x 32 switch: skipped");
        return;
    }
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    dil::test::Bitmap shot = s.grab();
    EXPECT2(shot.ok(), "the screen grabs");

    const char* ids[2]      = { "#sw", "#sw2" };
    const float want[2]     = { 16.0f, 24.0f };
    const char* which[2]    = { "off", "on" };
    for (int i = 0; i < 2; ++i)
    {
        const dil::Rect r = s.find(ids[i]).rect();
        const int ix = (int)(r.x + ui::Theme::switchPad());   // the indicator's left edge
        const int cy = (int)(r.y + r.h * 0.5f);
        const uint8_t* track = px(shot, ix + 4, cy);          // past the 2 dp outline
        // The thumb's span, outline to outline: the tick on an "on" thumb
        // (materialyou) is near the track's colour, so a run would break on it.
        const Span sp = span_row(shot, cy, ix + 3, ix + 52 - 3, track, 40);
        EXPECT2(fabsf((float)sp.width() - want[i]) <= 1.5f,
                std::string("the ") + which[i] + " thumb is " + num((float)sp.width()) + " px across (from "
                + num((float)(sp.first - ix)) + "); M3 and material2 draw " + num(want[i])
                + " (track " + rgb(shot, ix + 4, cy) + "; row: " + row_map(shot, cy, ix, ix + 52, track, 40) + ")");
    }
}

// Material Slider pads 6: the handle at
// value 0 begins 6 dp in from the control's edge, and the track runs between
// the handles' centres inside that. DIL's handle starts on the edge.
DIL_TEST(ControlsPass14, material2_slider_is_padded_six)
{
    if (!is_material2()) { EXPECT2(true, "not the material2 style: skipped"); return; }
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::Rect r = s.find("#sl").rect();
    dil::test::Bitmap shot = s.grab();
    EXPECT2(shot.ok(), "the screen grabs");
    uint8_t handle[3];
    theme_rgb(ui::Theme::handleColor(), handle);
    const int cy = (int)(r.y + r.h * 0.5f);
    int first = -1;
    for (int x = (int)r.x; x < (int)(r.x + 40.0f); ++x)
        if (diff3(px(shot, x, cy), handle) <= 24) { first = x; break; }
    EXPECT2(first >= 0, "the handle is drawn on the centre row");
    EXPECT2((float)(first - (int)r.x) >= 5.0f,
            "the handle starts " + num((float)(first - (int)r.x)) + " dp in; material2 Slider pads 6");
}

// AbstractButton with autoRepeat: every repeat says released + clicked,
// and the release at the end says released + clicked ONCE MORE --
// handleRelease triggers unless wasHeld (the hold timer's, never set on the
// repeat path) or wasDoubleClick; keyReleaseEvent triggers whenever
// `pressed`. (SpinBox indicators are the exception: a SpinBox skips
// the step when its repeat timer ran.)
DIL_TEST(ControlsPass14, autorepeat_release_clicks_once_more)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::Rect r = s.find("#ar").rect();
    const float cx = r.x + r.w * 0.5f;
    const float cy = r.y + r.h * 0.5f;

    s.press(1, cx, cy);
    s.advance(400);
    const int k = (int)s->arClicks();
    EXPECT2(k >= 2, "the repeats ran while held: " + num((float)k));
    s.release(1, cx, cy);
    s.frames(3);
    EXPECT_COMPARE((int)s->arClicks(), k + 1);
}

// Material ToolButton: padding 6 (6 a side round the label) on a
// Ripple background that is 48 x 48 at least -- a text ToolButton is 48 tall
// and 12 wider than its label.
DIL_TEST(ControlsPass14, material2_tool_button_is_a_touch_target)
{
    if (!is_material2()) { EXPECT2(true, "not the material2 style: skipped"); return; }
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::Rect tb = s.find("#tb").rect();
    const dil::Rect tl = s.find("#tbl").rect();
    EXPECT2(fabsf(tb.h - 48.0f) <= 1.0f,
            "the ToolButton is " + num(tb.h) + " tall; material2 ToolButton is 48 (its Ripple background)");
    EXPECT2(fabsf(tb.w - fmaxf(48.0f, tl.w + 12.0f)) <= 2.0f,
            "the ToolButton is " + num(tb.w) + " wide round a " + num(tl.w)
            + " label; it pads 6 a side on a background 48 wide at least");
}

// Material ToolButton draws its state as a CIRCLE whenever its content
// item is no wider than it is tall -- the content item being sized to the
// whole room inside the padding, that is the button no wider than tall:
// the skeleton's hamburger `contentItem:` (no text, no icon) on a 48 x 48
// button gets a disc 0.71 of the height; a long label gets the whole box.
DIL_TEST(ControlsPass14, material2_square_tool_button_state_is_a_disc)
{
    if (!is_material2()) { EXPECT2(true, "not the material2 style: skipped"); return; }
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::Rect h = s.find("#tbh").rect();
    EXPECT2(fabsf(h.w - 48.0f) <= 1.0f && fabsf(h.h - 48.0f) <= 1.0f,
            "the hamburger button is " + num(h.w) + " x " + num(h.h) + "; expected 48 x 48");
    const float disc = h.h * (1.0f - 2.0f * 0.1464f);   // 0.707 of the height
    EXPECT2(fabsf((float)s->tbhRadius() - disc * 0.5f) <= 0.5f,
            "the hamburger button's corner radius is " + num((float)s->tbhRadius()) + "; a disc of " + num(disc) + " wants " + num(disc * 0.5f));
    EXPECT2(fabsf((float)s->tbhInset() - (h.w - disc) * 0.5f) <= 0.5f,
            "the hamburger button's background is inset " + num((float)s->tbhInset()) + "; the disc sits " + num((h.w - disc) * 0.5f) + " in");
    const dil::Rect w = s.find("#tbw").rect();
    EXPECT2(w.w > w.h + 1.0f, "the long-label button is wider than tall: " + num(w.w) + " x " + num(w.h));
    EXPECT2((float)s->tbwRadius() <= 0.5f && (float)s->tbwInset() <= 0.5f,
            "the long-label button's state is the whole square box (radius " + num((float)s->tbwRadius())
            + ", inset " + num((float)s->tbwInset()) + ")");
}

// A ripple grows to the control's own silhouette: on a square-cornered tab
// the grown ripple fills the tab's corners, as its hover veil does (the reference's
// Ripple clips its wave to the same square). The ripple used to be drawn
// as a box rounded by the circle's radius, so once the circle outgrew a
// wide tab the end state was a pill with the corners left bare.
DIL_TEST(ControlsPass14, tab_ripple_grows_into_its_square_corners)
{
    if (ui::Theme::pressedOpacity() <= 0.0f) { EXPECT2(true, "no press layer in this style: skipped"); return; }
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::Rect b = s.find("#tab").rect();
    dil::test::Bitmap before = s.grab();
    EXPECT2(before.ok(), "the screen grabs");

    s.press(0, b.x + b.w * 0.5f, b.y + b.h * 0.5f);
    s.frames(30);   // ~480 ms: the 280 ms grow is over
    dil::test::Bitmap during = s.grab();
    EXPECT2(during.ok(), "the pressed screen grabs");
    s.release(0, b.x + b.w * 0.5f, b.y + b.h * 0.5f);
    s.frames(40);

    const int l = (int)b.x + 1, r = (int)(b.x + b.w) - 2;
    const int t = (int)b.y + 1, m = (int)(b.y + b.h) - 2;
    const int cx = (int)(b.x + b.w * 0.5f), cy = (int)(b.y + b.h * 0.5f);
    const int mid = diff3(px(before, cx, cy), px(during, cx, cy));
    EXPECT2(mid >= 3, "the middle is tinted under the finger (" + num((float)mid) + ")");
    const int corners[4][2] = { { l, t }, { r, t }, { l, m }, { r, m } };
    for (int i = 0; i < 4; ++i)
    {
        const int d = diff3(px(before, corners[i][0], corners[i][1]), px(during, corners[i][0], corners[i][1]));
        EXPECT2(d >= 3, "corner " + num((float)i) + " of the tab is tinted like the middle (changed by "
                + num((float)d) + " where the middle changed by " + num((float)mid) + ")");
    }
}

// A ToolTip shows ABOVE the item it belongs to: material
// places it at y: -implicitHeight - 24 (Basic: -3), so a finger on the
// control does not cover it. Material tip is also 32 tall at least
// (tooltipHeight) with 16 dp of horizontal padding.
DIL_TEST(ControlsPass14, tool_tip_shows_above_its_item)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    s.call(&Probe::fn_showTip);
    s.frames(8);
    EXPECT2(s->tipUp(), "the tip is up");
    const dil::Rect tip = s.find("#tip").rect();
    const dil::Rect btn = s.find("#tt").rect();
    EXPECT2(tip.h > 0.0f && tip.w > 0.0f, "the tip has a frame");
    EXPECT2(tip.y + tip.h <= btn.y + 0.5f,
            "the tip's bottom is at " + num(tip.y + tip.h) + ", the button's top at " + num(btn.y)
            + " (tip " + num(tip.y) + ".." + num(tip.y + tip.h) + ", button " + num(btn.y) + ".." + num(btn.y + btn.h)
            + "): it shows the tip above");
    if (is_material2())
        EXPECT2(tip.h >= 31.5f, "the tip is " + num(tip.h) + " tall; material2 tooltipHeight is 32");
}

// Material GroupBox indents its title by max(leftPadding, roundedScale)
// = 12 (the label's x); DIL's title starts on the box's edge.
DIL_TEST(ControlsPass14, material2_group_box_title_is_indented)
{
    if (!is_material2()) { EXPECT2(true, "not the material2 style: skipped"); return; }
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::Rect gb = s.find("#gb").rect();
    const dil::Rect t  = s.find("text:'Net'").rect();
    EXPECT2(fabsf((t.x - gb.x) - 12.0f) <= 1.0f,
            "the title starts " + num(t.x - gb.x) + " dp in; material2 GroupBox indents 12");
}

// Material MenuBarItem: padding 16 / 12 on a 40-tall background, so a
// bar item is 40 (a tall label line at most 43). DIL's is a flat Button,
// which in this style keeps the 6 dp shadow insets above and below: 52.
DIL_TEST(ControlsPass14, material2_menu_bar_item_is_forty_tall)
{
    if (!is_material2()) { EXPECT2(true, "not the material2 style: skipped"); return; }
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::Rect it = s.find("#mbi").rect();
    EXPECT2(it.h <= 44.0f, "the bar item is " + num(it.h) + " tall; material2 MenuBarItem is 40");
}

// A Dialog with no buttons is its content plus the paddings tall: the reference's
// footer is a DialogButtonBox with `visible: count > 0`, and a hidden footer
// takes no room. DIL's footer row keeps its bottom padding with no button in
// it, so a buttonless card carries the content padding twice at the foot.
DIL_TEST(ControlsPass14, buttonless_dialog_has_no_footer_room)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    s.call(&Probe::fn_dlgOpen);
    EXPECT2(s.settle(), "the open settles");
    EXPECT2(s->dlgUp(), "the dialog is up");
    const dil::Rect card = s.find("#dlg").rect();
    const float want = ui::Theme::dialogTopPadding() + 40.0f + ui::Theme::dialogPadding();
    EXPECT2(card.h > 0.0f, "the dialog has a frame");
    EXPECT2(fabsf(card.h - want) <= 1.5f,
            "the card is " + num(card.h) + " tall; the content and its paddings are " + num(want)
            + " (top " + num(ui::Theme::dialogTopPadding()) + ", bottom " + num(ui::Theme::dialogPadding()) + ")");
}
