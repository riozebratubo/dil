// Controls review PASS 16 (2026-10-08): orthogonality of sizes and UX, probed.
// Each check states the expected behaviour (Material sources) or the rule
// every style should keep. A failure at review time is a finding (see
// findings.md); after the fixes this is the regression suite. See
// controls-1008d-probe.dil for the screen.
//
//   .\tests\regress\dtest-run.ps1 -Dir controls-1008d -Dil controls-1008d-probe.dil -Cpp controls_1008d_dtest.cpp
//   ... -Style material2   (the style-parity checks are gated on that style's metrics)
#include "controls-1008d-probe.dil.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"
#include "dil/runtime/dil_keycodes.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#include <algorithm>
#include <string>

using dil::test::Screen;
using Probe = ui::ControlsProbe1008d;

namespace {

dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 420.0f;
    o.height = 1000.0f;
    o.scale  = 1.0f;   // px == dp
    return o;
}

std::string num(float v) { return std::to_string(v); }

std::string box(const dil::Rect& r)
{
    return num(r.x) + "," + num(r.y) + " " + num(r.w) + "x" + num(r.h);
}

// Whether this build's Theme is the material2 one (the only style that
// insets a Button 6 dp for its shadow).
bool is_material2() { return fabsf(ui::Theme::buttonInset() - 6.0f) < 0.01f; }

// The biggest RGB channel difference anywhere between two same-sized crops,
// and how many pixels differ by 6 or more.
int crop_diff(const dil::test::Bitmap& a, const dil::test::Bitmap& b, int& changed)
{
    changed = 0;
    if (!a.ok() || !b.ok() || a.w != b.w || a.h != b.h)
        return -1;
    int worst = 0;
    for (int y = 0; y < a.h; ++y)
        for (int x = 0; x < a.w; ++x)
        {
            const uint8_t* p = &a.rgba[((size_t)y * a.w + x) * 4];
            const uint8_t* q = &b.rgba[((size_t)y * b.w + x) * 4];
            int d = 0;
            for (int i = 0; i < 3; ++i)
                d = std::max(d, abs((int)p[i] - (int)q[i]));
            worst = std::max(worst, d);
            if (d >= 6)
                ++changed;
        }
    return worst;
}

} // namespace

// A DelayButton is a Button with a track: the T.DelayButton sizes itself by
// the same formula as T.Button (max(background + insets, content + paddings)),
// so the two stand the same height in a row. DIL's DelayButton wraps a Button
// that fills it and reports that Button's content size, which is under the
// Button's own minimum.
DIL_TEST(ControlsPass16, delay_button_stands_as_tall_as_a_button)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::Rect bt = s.find("#bt").rect();
    const dil::Rect db = s.find("#db").rect();
    EXPECT2(fabsf(db.h - bt.h) <= 0.5f,
            "a DelayButton is " + num(db.h) + " tall beside a Button of " + num(bt.h)
            + " with the same label (Button " + box(bt) + ", DelayButton " + box(db) + ")");
    const dil::Rect rb = s.find("#rbt").rect();
    EXPECT2(rb.h >= bt.h - 0.5f,
            "a RoundButton (" + num(rb.h) + ") is at least a Button tall (" + num(bt.h) + ")");
}

// A checkable ToolButton -- a toolbar toggle: bold, mute, filter -- must look
// checked. material2 tints its label with the accent; M3's selected icon
// button is filled; WinUI's checked button takes the accent. The same for a
// checkable flat Button (material2: Material.buttonColor(checked)). Judged
// by the ink and fill the control works out (a headless grab draws no glyphs;
// the raised Button's fill is the pixel control).
DIL_TEST(ControlsPass16, checkable_tool_button_looks_checked)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    dil::test::Bitmap nb0 = s.grab("#nbc");
    EXPECT2(nb0.ok(), "the raised button grabs");
    const uint32_t tbInk0 = s->tbcInk().u32(), tbFill0 = s->tbcFill().u32();
    const uint32_t fbInk0 = s->fbcInk().u32(), fbFill0 = s->fbcFill().u32();
    const uint32_t nbInk0 = s->nbcInk().u32(), nbFill0 = s->nbcFill().u32();
    s.call(&Probe::fn_checkBoth);
    EXPECT2(s.settle(), "the screen settles after the check");
    EXPECT2(s->tbcChecked(), "the tool button is checked");
    dil::test::Bitmap nb1 = s.grab("#nbc");
    int nbn = 0;
    const int nbd = crop_diff(nb0, nb1, nbn);
    char inks[260];
    snprintf(inks, sizeof inks,
             " [tool ink %08x -> %08x fill %08x -> %08x; flat ink %08x -> %08x fill %08x -> %08x; raised ink %08x -> %08x fill %08x -> %08x]",
             tbInk0, s->tbcInk().u32(), tbFill0, s->tbcFill().u32(), fbInk0, s->fbcInk().u32(), fbFill0, s->fbcFill().u32(),
             nbInk0, s->nbcInk().u32(), nbFill0, s->nbcFill().u32());
    const bool nbChanged = nbInk0 != s->nbcInk().u32() || nbFill0 != s->nbcFill().u32();
    EXPECT2(nbChanged, std::string("the control: a checked raised Button changes its ink or its fill") + inks);
    if (nbFill0 != s->nbcFill().u32())
        EXPECT2(nbd >= 12 && nbn >= 4,
                "...and its new fill is drawn (biggest change " + num((float)nbd) + " in " + num((float)nbn) + " pixels)");
    EXPECT2(tbInk0 != s->tbcInk().u32() || tbFill0 != s->tbcFill().u32(),
            std::string("a checked ToolButton changes its ink or its fill (material2: accent label; M3: filled)") + inks);
    EXPECT2(fbInk0 != s->fbcInk().u32() || fbFill0 != s->fbcFill().u32(),
            std::string("a checked flat Button changes its ink or its fill") + inks);
}

// A text box given a large face grows with it, as every the reference box does:
// TextField, ComboBox and SpinBox are all implicitHeight = max(textFieldHeight,
// contentHeight + topPadding + bottomPadding). A 48 px line in a 56 box with
// 8 dp paddings wants 64; DIL's TextField, ComboBox and SpinBox stay at
// textFieldMinHeight and the line runs out of the box. (A TextArea grows.)
DIL_TEST(ControlsPass16, text_boxes_grow_with_their_font)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::Rect tf = s.find("#tfl").rect();
    const dil::Rect cb = s.find("#cbl").rect();
    const dil::Rect sb = s.find("#sbl").rect();
    const dil::Rect ta = s.find("#tal").rect();
    const float padY = ui::Theme::textFieldPaddingY();
    const float wantTf = 48.0f + (float)s->tflPadY();
    const float wantBox = 48.0f + 2.0f * padY;
    EXPECT2(tf.h >= wantTf - 0.5f,
            "a TextField with a 48 px face is " + num(tf.h) + " tall; its line and paddings want " + num(wantTf)
            + " (expected: max(textFieldHeight, contentHeight + paddings))");
    EXPECT2(cb.h >= wantBox - 0.5f,
            "a ComboBox with a 48 px face is " + num(cb.h) + " tall; its line and paddings want " + num(wantBox));
    EXPECT2(sb.h >= wantBox - 0.5f,
            "a SpinBox with a 48 px face is " + num(sb.h) + " tall; its line and paddings want " + num(wantBox));
    EXPECT2(ta.h >= wantBox - 0.5f,
            "a TextArea with a 48 px face is " + num(ta.h) + " tall; its line and paddings want " + num(wantBox));
}

// A SwipeDelegate is an AbstractButton, as ItemDelegate and CheckDelegate
// are: Tab reaches it and Space clicks it (the acceptKeyClick). DIL's row
// takes no focus and hears no key.
DIL_TEST(ControlsPass16, swipe_delegate_takes_tab_and_space)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    s.call(&Probe::fn_focusSdb);
    s.frames(3);
    EXPECT2(s->sdbFocused(), "the button before the row has focus");
    s.key(dil::keys::Key_Tab);
    s.frames(3);
    EXPECT2(s->sdFocused(),
            std::string("one Tab from the button before lands on the SwipeDelegate (row focused: ")
            + (s->sdFocused() ? "yes" : "no") + ", button after: " + (s->sdaFocused() ? "yes" : "no") + ")");
    s.key(dil::keys::Key_Space);
    s.frames(3);
    EXPECT_COMPARE((int)s->sdClicks(), 1);
    s.key(dil::keys::Key_Tab);
    s.frames(3);
    EXPECT2(s->sdaFocused(), "a second Tab leaves the row for the button after it");
}

// the editable ComboBox (qquickcombobox.cpp acceptInput): Return on text
// that names no row sets currentIndex to -1 -- currentText goes empty -- and
// keeps what was typed in the field (editText; the `accepting` guard).
DIL_TEST(ControlsPass16, editable_combo_box_unknown_text_clears_the_index)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    EXPECT2(std::string(s->cmeEdit()) == "Lisbon", "editText starts as the current row's");
    const dil::Rect r = s.find("#cme").rect();
    s.tap(r.x + 30.0f, r.y + r.h * 0.5f);
    s.frames(10);
    s.key(dil::keys::Key_End);
    for (int i = 0; i < 6; ++i)
        s.key(dil::keys::Key_Backspace);
    s.type("nowhere");
    s.key(dil::keys::Key_Return);
    s.frames(10);
    EXPECT_COMPARE((int)s->cmeAcc(), 1);
    EXPECT2((int)s->cmeIdx() == -1,
            "after Return on text no row has, currentIndex is " + num((float)s->cmeIdx()) + "; expected -1");
    EXPECT2(std::string(s->cmeEdit()) == "nowhere",
            "the typed text stays in the field: '" + std::string(s->cmeEdit()) + "'");
    EXPECT2(std::string(s->cmeText()).empty(),
            "currentText is empty with no current row: '" + std::string(s->cmeText()) + "'");
}

// A MenuBarItem's type is the menu's: MenuBarItem reads
// The menu bar font, which Material sets to menuItemFont (16, regular),
// the same as its Menu. DIL's reads Theme.fontSize (14) at the Button's
// medium weight.
DIL_TEST(ControlsPass16, menu_bar_item_type_is_the_menus)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    EXPECT2(fabsf((float)s->mbiFont() - ui::Theme::menuFontSize()) <= 0.01f,
            "a MenuBarItem's type is " + num((float)s->mbiFont()) + "; the menu's (Theme.menuFontSize) is "
            + num(ui::Theme::menuFontSize()));
}

// (material2) CheckDelegate and SwipeDelegate read the list view font
// (Material: 16 regular); only ItemDelegate reads ItemView (14 medium). A
// the reference quirk, but it is what a Material app shows: a settings list of
// CheckDelegates is set in 16.
DIL_TEST(ControlsPass16, material2_check_and_swipe_rows_read_sixteen)
{
    if (!is_material2()) { EXPECT2(true, "not the material2 style: skipped"); return; }
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    EXPECT2(fabsf((float)s->idlFont() - 14.0f) <= 0.01f,
            "an ItemDelegate's type is " + num((float)s->idlFont()) + "; the ItemView font is 14");
    EXPECT2(fabsf((float)s->cdlFont() - 16.0f) <= 0.01f,
            "a CheckDelegate's type is " + num((float)s->cdlFont()) + "; the ListView font is 16");
    EXPECT2(fabsf((float)s->sdFont() - 16.0f) <= 0.01f,
            "a SwipeDelegate's type is " + num((float)s->sdFont()) + "; the ListView font is 16");
}

// A TabButton written with a width keeps it: TabBar (updateLayout) only
// shares the bar among the tabs with no width of their own. DIL's bar makes
// every tab the same width whatever one says.
DIL_TEST(ControlsPass16, tab_button_keeps_a_written_width)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::Rect bar = s.find("#tbx").rect();
    const dil::Rect a = s.find("#tx1").rect();
    const dil::Rect b = s.find("#tx2").rect();
    const dil::Rect c = s.find("#tx3").rect();
    const float rest = (bar.w - 60.0f - 2.0f * ui::Theme::tabSpacing()) * 0.5f;
    EXPECT2(fabsf(a.w - 60.0f) <= 0.5f,
            "the tab written width: 60 is " + num(a.w) + " wide (it keeps a tab's own width)");
    EXPECT2(fabsf(b.w - rest) <= 1.0f && fabsf(c.w - rest) <= 1.0f,
            "the other two share the rest: " + num(b.w) + " and " + num(c.w) + ", wanted " + num(rest));
}

// A ComboBox's list rows are MenuItem tall: the delegate IS a MenuItem
// (Material: menuItemHeight), so a combo list and a menu read as one.
DIL_TEST(ControlsPass16, combo_rows_are_menu_item_tall)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    EXPECT2(fabsf((float)s->cblRow() - ui::Theme::menuItemHeight()) <= 0.01f,
            "a combo box's rows are " + num((float)s->cblRow()) + " tall; a MenuItem is "
            + num(ui::Theme::menuItemHeight()) + " (the delegate is a MenuItem)");
}

// ---- the text area: its label, and its scroll bar ----------------------------

// How many pixels of a rect differ by 12 or more between two whole-screen grabs.
int rect_changed(const dil::test::Bitmap& a, const dil::test::Bitmap& b, int x0, int y0, int x1, int y1)
{
    int n = 0;
    for (int y = std::max(0, y0); y < std::min(y1, std::min(a.h, b.h)); ++y)
        for (int x = std::max(0, x0); x < std::min(x1, std::min(a.w, b.w)); ++x)
        {
            const uint8_t* p = &a.rgba[((size_t)y * a.w + x) * 4];
            const uint8_t* q = &b.rgba[((size_t)y * b.w + x) * 4];
            int d = 0;
            for (int i = 0; i < 3; ++i)
                d = std::max(d, abs((int)p[i] - (int)q[i]));
            if (d >= 12)
                ++n;
        }
    return n;
}

// A TextArea floats its label as a TextField does, where the style floats
// one (Material TextArea: the same FloatingPlaceholderText): half of it
// above the box, centred on the top edge, the area itself a text box tall.
DIL_TEST(ControlsPass16, text_area_floats_its_label_like_a_field)
{
    if (!ui::Theme::textFieldFloatingLabel()) { EXPECT2(true, "no floating label in this style: skipped"); return; }
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::Rect ta = s.find("#tfa").rect();
    const dil::Rect l  = s.find("text:'Notes'").rect();
    const float over = (float)s->tfaOverhang();
    EXPECT2(over > 0.5f, "a text area with a label has an overhang (" + num(over) + ")");
    EXPECT2(fabsf((float)s->tfaTopInset()) <= 0.01f, "standing alone it takes no inset (" + num((float)s->tfaTopInset()) + ")");
    EXPECT2(fabsf((l.y + l.h * 0.5f) - ta.y) <= 2.0f,
            "the label's middle rides the box's top edge: label centre " + num(l.y + l.h * 0.5f) + ", box top "
            + num(ta.y) + " (label " + box(l) + ", area " + box(ta) + ")");
    EXPECT2(fabsf(ta.h - ui::Theme::textFieldMinHeight()) <= 1.0f,
            "a one-line area with a floated label is " + num(ta.h) + " tall (textFieldMinHeight "
            + num(ui::Theme::textFieldMinHeight()) + ")");
}

// A TextArea given a height its text is taller than scrolls the text inside
// its box, and a bar along the box's right edge shows while the text moves
// (the style's colours), then fades once it rests.
DIL_TEST(ControlsPass16, text_area_taller_than_its_box_scrolls_and_shows_a_bar)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    s.call(&Probe::fn_fillAreas);
    s.frames(5);
    const dil::Rect ta = s.find("#tao").rect();
    dil::test::Bitmap before = s.grab();
    EXPECT2(before.ok(), "the screen grabs");
    const float cx = ta.x + ta.w * 0.5f, cy = ta.y + ta.h * 0.5f;
    s.wheel(cx, cy, 0.0f, -1.0f);
    s.wheel(cx, cy, 0.0f, -1.0f);
    s.frames(3);
    dil::test::Bitmap during = s.grab();
    const int x0 = (int)(ta.x + ta.w) - 9, x1 = (int)(ta.x + ta.w) - 1;
    const int y0 = (int)ta.y + 4, y1 = (int)(ta.y + ta.h) - 4;
    // (The text itself cannot be seen to move: a headless grab draws no
    // glyphs. The bar below shows only when the view took the wheel, which it
    // does only with something to scroll.)
    const int barOn = rect_changed(before, during, x0, y0, x1, y1);
    EXPECT2(barOn >= 10, "a scroll bar shows along the box's right edge while the text moves: "
            + num((float)barOn) + " pixels changed in the edge strip");
    s.advance(3500);
    dil::test::Bitmap after = s.grab();
    const int barOff = rect_changed(during, after, x0, y0, x1, y1);
    EXPECT2(barOff >= 10, "the bar is gone once the text rests: " + num((float)barOff)
            + " strip pixels changed back (none would mean it stayed)");
}

// A TextArea that is the one child of a bare ScrollView fills it and the view
// scrolls it (as before); the view, having no bar of its own, is handed the
// area's -- and in a view (which clips) the area insets itself by its label's
// overhang, as TextArea does in a clipping Flickable.
DIL_TEST(ControlsPass16, text_area_in_a_bare_scroll_view_lends_it_the_bar)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    s.call(&Probe::fn_fillAreas);
    s.frames(5);
    EXPECT2(fabsf((float)s->tab2TopInset() - (float)s->tab2Overhang()) <= 0.01f,
            "in a view the area takes its overhang into its bounds: topInset " + num((float)s->tab2TopInset())
            + ", overhang " + num((float)s->tab2Overhang()));
    const dil::Rect sv = s.find("#svb").rect();
    dil::test::Bitmap before = s.grab();
    const float cx = sv.x + sv.w * 0.5f, cy = sv.y + sv.h * 0.5f;
    s.wheel(cx, cy, 0.0f, -1.0f);
    s.wheel(cx, cy, 0.0f, -1.0f);
    s.frames(3);
    EXPECT2((float)s->svbOffset() > 5.0f, "the view scrolled the area: offset " + num((float)s->svbOffset()));
    dil::test::Bitmap during = s.grab();
    const int x0 = (int)(sv.x + sv.w) - 9, x1 = (int)(sv.x + sv.w) - 1;
    const int y0 = (int)sv.y + 4, y1 = (int)(sv.y + sv.h) - 4;
    const int barOn = rect_changed(before, during, x0, y0, x1, y1);
    EXPECT2(barOn >= 10, "the view shows the area's bar along its right edge while it scrolls: "
            + num((float)barOn) + " pixels changed in the edge strip");
    s.advance(3500);
    dil::test::Bitmap after = s.grab();
    const int barOff = rect_changed(during, after, x0, y0, x1, y1);
    EXPECT2(barOff >= 10, "the bar is gone once the view rests: " + num((float)barOff) + " strip pixels changed back");
}
