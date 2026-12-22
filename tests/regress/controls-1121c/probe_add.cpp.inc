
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
