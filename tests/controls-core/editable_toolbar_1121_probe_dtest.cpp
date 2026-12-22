// EditableToolBar (editable-toolbar-1121-probe.dil).
//
//   .\tests\controls-core\editable-toolbar-1121-dtest.ps1
//
// The probe's bar: a b | c d(d1 d2) and a pinned e, each 40 wide, no padding
// or spacing, in a 400 dp row: a 0, b 40, the divider 80 (1 wide), c 81, d1
// 121, d2 161, e at the right-hand end (360).
#include "editable-toolbar-1121-probe.dil.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <cstdio>
#include <string>

using dil::test::Screen;
using P = ui::EditableToolbar1121;

namespace {

dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 400.0f;
    o.height = 60.0f;
    o.scale  = 1.0f;
    return o;
}

std::string text(Screen<P>& s, std::string (P::*f)(const dil::Ctx&))
{
    std::string v;
    s.call_with([&](P& x, const dil::Ctx& c) { v = (x.*f)(c); });
    return v;
}

double at(Screen<P>& s, const char* which)
{
    double v = 0;
    s.call_with([&](P& x, const dil::Ctx& c) { v = x.fn_at(c, which); });
    return v;
}

int divs(Screen<P>& s)
{
    int v = 0;
    s.call_with([&](P& x, const dil::Ctx& c) { v = x.fn_divs(c); });
    return v;
}

bool more(Screen<P>& s)
{
    bool v = false;
    s.call_with([&](P& x, const dil::Ctx& c) { v = x.fn_moreShown(c); });
    return v;
}

void set_order(Screen<P>& s, const char* o, const char* k)
{
    s.call_with([&](P& x, const dil::Ctx& c) { x.fn_setOrder(c, o, k); });
    s.frames(3);
}

}   // namespace

// The written order is the default, a marker its divider; e stays at the end.
DIL_TEST(EditableToolbar1121, written_order_is_the_default)
{
    Screen<P> s(opts());
    s.frames(3);
    DIL_EXPECT_COMPARE(text(s, &P::fn_defaultsText), std::string("a,b,div,c,d"));
    DIL_EXPECT_COMPARE(text(s, &P::fn_keysText), std::string("a,b,div,c,d"));
    DIL_EXPECT_COMPARE(at(s, "a"), 0.0);
    DIL_EXPECT_COMPARE(at(s, "b"), 40.0);
    DIL_EXPECT_COMPARE(divs(s), 1);
    DIL_EXPECT_COMPARE(at(s, "c"), 81.0);
    DIL_EXPECT_COMPARE(at(s, "d1"), 121.0);
    DIL_EXPECT_COMPARE(at(s, "d2"), 161.0);
    DIL_EXPECT_COMPARE(at(s, "e"), 360.0);
    DIL_EXPECT(!more(s));
}

// A saved order: the group moves as one, a deleted piece is gone, a piece
// that may not be deleted comes back after its default neighbour, an unknown
// key is dropped.
DIL_TEST(EditableToolbar1121, saved_order_is_merged)
{
    Screen<P> s(opts());
    s.frames(3);
    set_order(s, "d,zz,a", "a,b,c,d");
    // b known and absent: deleted. c fixed: back after b's place -> after a
    // (its nearest default-order neighbour that is there).
    DIL_EXPECT_COMPARE(text(s, &P::fn_keysText), std::string("d,a,c"));
    DIL_EXPECT_COMPARE(at(s, "d1"), 0.0);
    DIL_EXPECT_COMPARE(at(s, "d2"), 40.0);
    DIL_EXPECT_COMPARE(at(s, "a"), 80.0);
    DIL_EXPECT_COMPARE(at(s, "c"), 120.0);
    DIL_EXPECT_COMPARE(at(s, "b"), -1.0);
    DIL_EXPECT_COMPARE(divs(s), 0);
    DIL_EXPECT_COMPARE(text(s, &P::fn_deletedText), std::string("b"));
    // A key it never knew of (b, not in known) is new: put in after a.
    set_order(s, "d,a", "a,c,d");
    DIL_EXPECT_COMPARE(text(s, &P::fn_keysText), std::string("d,a,b,c"));
}

// A divider at either end or next to another is not shown.
DIL_TEST(EditableToolbar1121, divider_rule)
{
    Screen<P> s(opts());
    s.frames(3);
    set_order(s, "div,a,div,div,b,div", "a,b,c,d");
    DIL_EXPECT_COMPARE(divs(s), 1);
    DIL_EXPECT_COMPARE(at(s, "a"), 0.0);
    DIL_EXPECT_COMPARE(at(s, "b"), 41.0);
    // (c, which may not be deleted, came back after b; d was deleted.)
    DIL_EXPECT_COMPARE(text(s, &P::fn_keysText), std::string("div,a,div,div,b,c,div"));
    // b hidden by the app: one divider still between a and c.
    s->set_showB(false);
    s.frames(3);
    DIL_EXPECT_COMPARE(divs(s), 1);
    DIL_EXPECT_COMPARE(at(s, "c"), 41.0);
}

// Too narrow: the rightmost pieces go into ⋯, each item of a group a row of
// its own by its action; wide again, they come back.
DIL_TEST(EditableToolbar1121, overflow_goes_into_more)
{
    Screen<P> s(opts());
    s.frames(3);
    s->set_barW(200.0);
    s.frames(4);
    DIL_EXPECT(more(s));
    DIL_EXPECT_COMPARE(at(s, "d1"), -1.0);
    DIL_EXPECT_COMPARE(at(s, "d2"), -1.0);
    // a b | c d1 d2 is 201 dp with e's 40 and ⋯ (material's ToolButton, over
    // 40): d goes first, then c; the divider, with nothing after it, goes too.
    DIL_EXPECT_COMPARE(text(s, &P::fn_cutText), std::string("c,d1,d2"));
    DIL_EXPECT_COMPARE(at(s, "c"), -1.0);
    DIL_EXPECT_COMPARE(at(s, "b"), 40.0);
    DIL_EXPECT_COMPARE(divs(s), 0);
    DIL_EXPECT_COMPARE(text(s, &P::fn_textA), std::string("Ay"));
    s->set_barW(400.0);
    s.frames(4);
    DIL_EXPECT(!more(s));
    DIL_EXPECT_COMPARE(at(s, "d1"), 121.0);
    DIL_EXPECT_COMPARE(text(s, &P::fn_cutText), std::string(""));
}

// Arranged: a copy of the order is edited; save() hands it back with what it
// was made against; the default order is saved as empty lists.
DIL_TEST(EditableToolbar1121, edit_and_save)
{
    Screen<P> s(opts());
    s.frames(3);
    s.call(&P::fn_edit);
    s.frames(3);
    s.call_with([](P& x, const dil::Ctx& c) { x.fn_move(c, 0, 2); });
    s.frames(3);
    DIL_EXPECT_COMPARE(text(s, &P::fn_keysText), std::string("b,div,a,c,d"));
    DIL_EXPECT_COMPARE(at(s, "b"), 0.0);
    s.call_with([](P& x, const dil::Ctx& c) { x.fn_insert(c, 0, "div"); });
    s.call_with([](P& x, const dil::Ctx& c) { x.fn_remove(c, 4); });   // c: fixed, but removed() is the list's own
    s.frames(3);
    s.call(&P::fn_save);
    s.frames(3);
    DIL_EXPECT_COMPARE(text(s, &P::fn_savedText), std::string("b,div,div,a,d|a,b,c,d"));
    // c may not be deleted: the merge puts it back, after b (its nearest
    // default-order neighbour there).
    DIL_EXPECT_COMPARE(text(s, &P::fn_keysText), std::string("b,c,div,div,a,d"));
    // Reset to default and save: empty lists.
    s.call(&P::fn_edit);
    s.call(&P::fn_reset);
    s.call(&P::fn_save);
    s.frames(3);
    DIL_EXPECT_COMPARE(text(s, &P::fn_savedText), std::string("|"));
    DIL_EXPECT_COMPARE(text(s, &P::fn_keysText), std::string("a,b,div,c,d"));
}

// Discard drops the copy.
DIL_TEST(EditableToolbar1121, discard)
{
    Screen<P> s(opts());
    s.frames(3);
    s.call(&P::fn_edit);
    s.call_with([](P& x, const dil::Ctx& c) { x.fn_move(c, 0, 3); });
    s.frames(2);
    s.call(&P::fn_discard);
    s.frames(3);
    DIL_EXPECT_COMPARE(text(s, &P::fn_keysText), std::string("a,b,div,c,d"));
    DIL_EXPECT_COMPARE(at(s, "a"), 0.0);
}

// Arranged: every divider is a handle (10 dp), every piece shown, e pinned
// over the pieces in a bar too narrow for them, the pieces ending where it begins.
DIL_TEST(EditableToolbar1121, edit_mode_geometry)
{
    Screen<P> s(opts());
    s.frames(3);
    s.call(&P::fn_edit);
    s.frames(4);
    DIL_EXPECT_COMPARE(at(s, "b"), 40.0);
    DIL_EXPECT_COMPARE(at(s, "c"), 90.0);   // the divider's handle: 10
    DIL_EXPECT_COMPARE(at(s, "e"), 360.0);
    s->set_barW(150.0);
    s.frames(4);
    DIL_EXPECT_COMPARE(at(s, "e"), 110.0);   // pinned at the right-hand edge
    DIL_EXPECT_COMPARE(at(s, "d2"), 170.0);  // still laid out, under it / cut at the edge
    double r = 0;
    s.call_with([&](P& x, const dil::Ctx& c) { (void)c; r = x.fn_editRight(); });
    DIL_EXPECT_COMPARE(r, 110.0);
    DIL_EXPECT(!more(s));
}

// An app Repeater among the pieces refills the bar's row when its count
// changes: the order, ⋯ and the bar's own items survive it.
DIL_TEST(EditableToolbar1121, repeater_refill_keeps_the_order)
{
    Screen<P> s(opts());
    s.frames(3);
    std::string k;
    s.call_with([&](P& x, const dil::Ctx& c) { k = x.fn_keys2(c); });
    DIL_EXPECT_COMPARE(k, std::string("x,r0,r1,y"));
    s->set_order2({ "y", "r1", "x", "r0" });
    s.frames(3);
    double xy = 0, xx = 0;
    s.call_with([&](P& x, const dil::Ctx& c) { xy = x.fn_x2(c, "y"); xx = x.fn_x2(c, "x"); });
    DIL_EXPECT_COMPARE(xy, 0.0);
    DIL_EXPECT_COMPARE(xx, 50.0);   // y 30 + r1 20
    int before = 0;
    s.call_with([&](P& x, const dil::Ctx& c) { before = x.fn_kids2(c); });
    s->set_reps(3);   // r2 is new: it goes after r1, its default neighbour
    s.frames(4);
    s.call_with([&](P& x, const dil::Ctx& c) { k = x.fn_keys2(c); xy = x.fn_x2(c, "y"); xx = x.fn_x2(c, "x"); });
    DIL_EXPECT_COMPARE(k, std::string("y,r1,r2,x,r0"));
    DIL_EXPECT_COMPARE(xy, 0.0);
    DIL_EXPECT_COMPARE(xx, 70.0);
    int after = 0;
    s.call_with([&](P& x, const dil::Ctx& c) { after = x.fn_kids2(c); });
    DIL_EXPECT_COMPARE(after, before + 2);   // r2, and an outline for the fifth piece
}

// The model variant: rows in order, "div" a default divider, a group one
// piece by its group, `fixed` and `disabled` as written.
DIL_TEST(EditableToolbar1121, model_variant)
{
    Screen<P> s(opts());
    s.frames(3);
    std::string d, f, t;
    s.call_with([&](P& x, const dil::Ctx& c) { d = x.fn_defaults3(c); f = x.fn_fixed3(c); t = x.fn_text3(c, "zoomOut"); });
    DIL_EXPECT_COMPARE(d, std::string("back,div,copy,zoom"));
    DIL_EXPECT_COMPARE(f, std::string("zoom"));
    DIL_EXPECT_COMPARE(t, std::string("Out"));
    bool on = false;
    s.call_with([&](P& x, const dil::Ctx& c) { on = x.fn_enabled3(c, "copy"); });
    DIL_EXPECT(on);
    std::string d4;
    s.call_with([&](P& x, const dil::Ctx& c) { d4 = x.fn_defaults4(c); });
    DIL_EXPECT_COMPARE(d4, std::string("one,two"));   // a delegate of its own: the same pieces
    s->set_copyOff(true);
    s.frames(3);
    s.call_with([&](P& x, const dil::Ctx& c) { on = x.fn_enabled3(c, "copy"); });
    DIL_EXPECT(!on);
}


// A piece gone into ⋯ is neither drawn nor hit where it last was (BoxLayout
// paint/hit skip what the bar took out; d1 is red).
DIL_TEST(EditableToolbar1121, cut_piece_is_not_drawn)
{
    Screen<P> s(opts());
    s.frames(3);
    const auto red_at = [&](int x, int y) {
        const dil::test::Bitmap b = s.grab();
        const size_t            i = ((size_t)y * (size_t)b.w + (size_t)x) * 4;
        return b.rgba[i] > 200 && b.rgba[i + 1] < 60 && b.rgba[i + 2] < 60;
    };
    DIL_EXPECT(red_at(140, 15));   // d1 at 121..161
    s->set_barW(200.0);
    s.frames(4);
    DIL_EXPECT_COMPARE(at(s, "d1"), -1.0);
    for (int x = 0; x < 200; x += 4)
        DIL_EXPECT(!red_at(x, 15));
}

// ---- review 2026-11-21c ----------------

namespace {

dil::test::ScreenOptions tall()
{
    dil::test::ScreenOptions o = opts();
    o.height = 320.0f;
    return o;
}

double num(Screen<P>& s, double (P::*f)(const dil::Ctx&, const std::string&), const char* a)
{
    double v = 0;
    s.call_with([&](P& x, const dil::Ctx& c) { v = (x.*f)(c, a); });
    return v;
}

}   // namespace

// #1: a piece dragged past its neighbour stays the faint one at its new place.
DIL_TEST(EditableToolbar1121, drag_keeps_the_dragged_piece_faint)
{
    Screen<P> s(opts());
    s.frames(3);
    s.call(&P::fn_edit);
    s.frames(3);
    const auto M = dil::PointerDevice::Mouse;
    s.press(1, 20, 20, M);
    s.move(1, 30, 20, M);
    s.frames(2);
    DIL_EXPECT(num(s, &P::fn_opacityOf, "a") < 0.5);
    s.move(1, 65, 20, M);   // past b's middle (60): a goes after b
    s.frames(3);
    DIL_EXPECT_COMPARE(text(s, &P::fn_keysText), std::string("b,a,div,c,d"));
    DIL_EXPECT(num(s, &P::fn_opacityOf, "a") < 0.5);
    DIL_EXPECT_COMPARE(num(s, &P::fn_opacityOf, "b"), 1.0);
    s.release(1, 65, 20, M);
    s.frames(2);
    DIL_EXPECT_COMPARE(num(s, &P::fn_opacityOf, "a"), 1.0);
    DIL_EXPECT_COMPARE(num(s, &P::fn_opacityOf, "b"), 1.0);
}

// #6: a press taken away mid-drag leaves nothing faint.
DIL_TEST(EditableToolbar1121, cancelled_drag_ends)
{
    Screen<P> s(opts());
    s.frames(3);
    s.call(&P::fn_edit);
    s.frames(3);
    const auto M = dil::PointerDevice::Mouse;
    s.press(1, 20, 20, M);
    s.move(1, 30, 20, M);
    s.frames(2);
    DIL_EXPECT(num(s, &P::fn_opacityOf, "a") < 0.5);
    s.cancel_input();
    s.frames(2);
    DIL_EXPECT_COMPARE(num(s, &P::fn_opacityOf, "a"), 1.0);
}

// #3, #4, #5: a stretching piece shrinks before anything goes into ⋯; a
// group is one ⋯ row; a group is named by its items or its groupText.
DIL_TEST(EditableToolbar1121, stretch_group_rows_and_names)
{
    Screen<P> s(tall());
    s.frames(3);
    DIL_EXPECT_COMPARE(text(s, &P::fn_cut5), std::string(""));
    double w = 0;
    s.call_with([&](P& x, const dil::Ctx& c) { w = x.fn_w5(c); });
    DIL_EXPECT_COMPARE(w, 80.0);   // 200 - a 40 - g 80
    s->set_bar5W(140.0);
    s.frames(4);
    DIL_EXPECT_COMPARE(text(s, &P::fn_cut5), std::string("g"));
    std::string t, z;
    s.call_with([&](P& x, const dil::Ctx& c) { t = x.fn_text5(c, "g"); z = x.fn_text3g(c); });
    DIL_EXPECT_COMPARE(t, std::string("G one, G two"));
    DIL_EXPECT_COMPARE(z, std::string("Zoom"));
}

// #8, #9, #11: where a menu inserts; overflow off in a short bar pins the
// end items at the end, clips the row, and a press between them is nobody's.
DIL_TEST(EditableToolbar1121, slot_and_pinned_ends_with_overflow_off)
{
    Screen<P> s(tall());
    s.frames(3);
    s.call(&P::fn_edit6);
    s.frames(3);
    int a = 0, b = 0, d = 0, e = 0;
    s.call_with([&](P& x, const dil::Ctx& c) {
        a = x.fn_slot6(c, 20);    // on p1
        b = x.fn_slot6(c, 45);    // between p1 and p2
        d = x.fn_slot6(c, 95);    // between p2 and p3
        e = x.fn_slot6(c, 145);   // past p3
    });
    DIL_EXPECT_COMPARE(a, 1);
    DIL_EXPECT_COMPARE(b, 1);
    DIL_EXPECT_COMPARE(d, 2);
    DIL_EXPECT_COMPARE(e, 3);
    s.call(&P::fn_discard6);
    s.frames(2);

    s->set_over6(false);
    s->set_bar6W(150.0);
    s.frames(4);
    bool clip = false;
    s.call_with([&](P& x, const dil::Ctx& c) { clip = x.fn_clip6(c); });
    DIL_EXPECT(clip);
    DIL_EXPECT_COMPARE(num(s, &P::fn_x6, "e62"), 110.0);
    DIL_EXPECT_COMPARE(num(s, &P::fn_x6, "e61"), 60.0);
    s.tap(20, 220);    // p1: heard
    s.frames(2);
    DIL_EXPECT_COMPARE(s->hits6(), 1);
    s.tap(105, 220);   // between e61 and e62, over p3: nobody's
    s.frames(2);
    DIL_EXPECT_COMPARE(s->hits6(), 1);
}

// #2: right to left, the end item is at the left-hand end; arranged in a
// short bar it is pinned there and the pieces' part is right of it.
DIL_TEST(EditableToolbar1121, right_to_left)
{
    Screen<P> s(tall());
    s.frames(3);
    DIL_EXPECT_COMPARE(num(s, &P::fn_x7, "e"), 0.0);
    DIL_EXPECT_COMPARE(num(s, &P::fn_x7, "a"), 360.0);
    DIL_EXPECT_COMPARE(num(s, &P::fn_x7, "c"), 280.0);
    s.call(&P::fn_edit7);
    s->set_bar7W(120.0);
    s.frames(4);
    DIL_EXPECT_COMPARE(num(s, &P::fn_x7, "e"), 0.0);
    DIL_EXPECT_COMPARE(num(s, &P::fn_x7, "a"), 80.0);
    double r = 0;
    bool   rtl = false;
    s.call_with([&](P& x, const dil::Ctx& c) { (void)c; r = x.fn_editRight7(); rtl = x.fn_rtl7(); });
    DIL_EXPECT(rtl);
    DIL_EXPECT_COMPARE(r, 40.0);
}
