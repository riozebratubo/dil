// The DIL framework review of 2026-11-02g: each check failed before its fix.
// Built and run by tests\regress\dtest-run.ps1, in
// tests\regress\probes-material-bundle.ps1's exe.
//
//   .\tests\regress\framework-1102g\framework-1102g-dtest.ps1
#include "framework-1102g.dil.h"

#include "dil/runtime/dil_table.h"
#include "dil/runtime/dil_tree.h"
#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

using dil::test::Screen;

namespace {

dil::test::ScreenOptions opts1102g(float w, float h)
{
    dil::test::ScreenOptions o;
    o.width  = w;
    o.height = h;
    o.scale  = 1.0f;
    return o;
}

} // namespace

// focus::settle() blurs a hidden field, whose onEditingFinished says
// `focus = false`: that took the field out of the list settle() was walking,
// and settle() then erased whatever had moved into its slot -- another
// scope's field, which lost its focus for good (or, the field being last,
// erase(end())). Frames, not settle(): a focused field's caret blinks.
DIL_TEST(FocusSettle, editing_finished_giving_focus_up_while_hidden)
{
    Screen<ui::FocusSettle> s(opts1102g(300.0f, 300.0f));
    s.frames(3);
    EXPECT2(s->otherHasFocus(), "the other field has focus in its scope");
    s->set_shown(false);
    s.frames(3);
    EXPECT_COMPARE((int)s->finished(), 1);
    EXPECT2(s->otherHasFocus(), "the other field kept its focus");
}

// `focus: true` written on a TextField reached the control's root, not its
// editor, so typing went nowhere; `focus` read false after forceActiveFocus().
DIL_TEST(FieldFocus, focus_written_on_a_text_field_is_its_editors)
{
    Screen<ui::FieldFocus> s(opts1102g(300.0f, 200.0f));
    s.frames(4);
    EXPECT2(s->fieldActive(), "activeFocus");
    EXPECT2(s->fieldFocus(), "focus");
    s.type("ab");
    s.frames(3);
    EXPECT_COMPARE(s->typed(), std::string("ab"));
}

DIL_TEST(FieldFocus, focus_reads_true_after_force_active_focus)
{
    Screen<ui::FieldFocus2> s(opts1102g(300.0f, 200.0f));
    s.frames(2);
    s.call(&ui::FieldFocus2::fn_go);
    s.frames(4);
    EXPECT2(s->fieldActive(), "activeFocus");
    EXPECT2(s->fieldFocus(), "focus");
    s.type("ab");
    s.frames(3);
    EXPECT_COMPARE(s->typed(), std::string("ab"));
}

// TextField is in the Tab chain, as the is.
DIL_TEST(FieldFocus, tab_moves_between_text_fields)
{
    Screen<ui::FieldTabs> s(opts1102g(300.0f, 200.0f));
    s.frames(2);
    s.call(&ui::FieldTabs::fn_start);
    s.type("1");
    s.key(dil::keys::Key_Tab);
    s.type("2");
    s.key(dil::keys::Key_Backtab, dil::keys::ShiftModifier);
    s.type("3");
    s.frames(2);
    EXPECT_COMPARE(s->first(), std::string("13"));
    EXPECT_COMPARE(s->second(), std::string("2"));
}

// Keys on a TextField hear a key once, before the editor types it (the
// editor's Keys.forwardTo): a key the editor leaves -- Up -- reached the
// control's Keys a second time on its way up.
DIL_TEST(FieldFocus, keys_on_a_text_field_hear_a_key_once)
{
    Screen<ui::FieldKeys> s(opts1102g(300.0f, 200.0f));
    s.frames(3);
    s.type("axb");
    s.frames(2);
    EXPECT_COMPARE(s->typed(), std::string("ab"));
    EXPECT_COMPARE((int)s->seen(), 3);
    s.key(dil::keys::Key_Up);
    s.frames(2);
    EXPECT_COMPARE((int)s->seen(), 4);
}

// dilc: a binding to a polled reading (`lv.currentIndex`) read -1 in the first
// recompute; the view then made it 0, the seen_ member's default, and it was
// never read again. And a list emptied and refilled starts at row 0 again
// unless currentIndex was written as -1 (the currentIndexCleared).
DIL_TEST(CurrentRefill, a_list_emptied_and_filled_again_has_row_0_current)
{
    Screen<ui::CurrentRefill> s(opts1102g(200.0f, 300.0f));
    s.frames(3);
    EXPECT_COMPARE((int)s->current(), 0);
    s.call_with([](ui::CurrentRefill& x, const dil::Ctx& c) { x.fn_pick(c, 2); });
    s.frames(2);
    EXPECT_COMPARE((int)s->current(), 2);
    s.call(&ui::CurrentRefill::fn_emptyAndRefill);
    s.frames(3);
    EXPECT_COMPARE((int)s->current(), 0);
    s.call(&ui::CurrentRefill::fn_emptyOnly);
    s.frames(2);
    EXPECT_COMPARE((int)s->current(), -1);
    s.call(&ui::CurrentRefill::fn_refill);
    s.frames(2);
    EXPECT_COMPARE((int)s->current(), 0);
    s.call_with([](ui::CurrentRefill& x, const dil::Ctx& c) { x.fn_pick(c, -1); });
    s.call(&ui::CurrentRefill::fn_emptyAndRefill);
    s.frames(3);
    EXPECT_COMPARE((int)s->current(), -1);
}

// A TapHandler held past its long press: longPressed, and no tapped.
DIL_TEST(TapLong, no_tap_after_a_long_press)
{
    Screen<ui::TapLong> s(opts1102g(200.0f, 200.0f));
    s.frames(2);
    s.press(1, 50, 50);
    s.advance(1500);
    s.release(1, 50, 50);
    s.frames(2);
    EXPECT_COMPARE((int)s->longs(), 1);
    EXPECT_COMPARE((int)s->taps(), 0);
    s.press(1, 50, 50);
    s.frames(2);
    s.release(1, 50, 50);
    s.frames(2);
    EXPECT_COMPARE((int)s->taps(), 1);
}

// The current row removed: the row before it is current, or the one after it.
DIL_TEST(TableCurrent, removing_the_current_row_moves_current)
{
    Screen<ui::TableCurrent> s(opts1102g(200.0f, 200.0f));
    s.frames(3);
    dil::TableView* t = dynamic_cast<dil::TableView*>(s.find("#table").item());
    VERIFY(t);
    t->set_current_cell(2, 0);
    s.frames(2);
    s.call_with([](ui::TableCurrent& x, const dil::Ctx& c) { x.fn_drop(c, 2); });
    EXPECT_COMPARE(t->current_row(), 1);
    EXPECT_COMPARE((int)s->currentRow(), 1);
    t->set_current_cell(0, 0);
    s.frames(2);
    s.call_with([](ui::TableCurrent& x, const dil::Ctx& c) { x.fn_drop(c, 0); });
    EXPECT_COMPARE(t->current_row(), 0);
}

namespace {

struct TcRow { int id = 0; };
struct TcNode { int id; std::vector<TcNode*> kids; };
struct TcTree : dil::TreeModel<TcRow>
{
    TcNode top{ 0, {} };
    mutable TcRow tmp;
    const TcNode* at(const dil::TreePath& p) const
    {
        const TcNode* n = &top;
        for (int i : p)
        {
            if (i < 0 || i >= (int)n->kids.size())
                return nullptr;
            n = n->kids[(size_t)i];
        }
        return n;
    }
    int child_count(const dil::TreePath& p) const override
    {
        const TcNode* n = at(p);
        return n ? (int)n->kids.size() : 0;
    }
    const TcRow& node(const dil::TreePath& p) const override
    {
        const TcNode* n = at(p);
        tmp.id = n ? n->id : -1;
        return tmp;
    }
};

} // namespace

// TreeChildren follows the node it shows, as the rootIndex (persistent).
DIL_TEST(TreeChildren, follows_its_root_node)
{
    TcTree t;
    TcNode a{ 1, {} }, b{ 2, {} }, c{ 3, {} }, b1{ 21, {} }, b2{ 22, {} }, a1{ 11, {} }, z{ 9, {} };
    b.kids = { &b1, &b2 };
    a.kids = { &a1 };
    t.top.kids = { &a, &b, &c };
    dil::TreeChildren<TcRow> kids;
    kids.set_tree(&t);
    kids.set_root({ 1 });
    EXPECT_COMPARE(kids.row(0).id, 21);

    t.top.kids.insert(t.top.kids.begin(), &z);   // before b
    t.inserted({}, 0, 0);
    EXPECT_COMPARE(kids.count(), 2);
    EXPECT_COMPARE(kids.row(0).id, 21);

    t.top.kids.erase(t.top.kids.begin());   // z again
    t.removed({}, 0, 0);
    EXPECT_COMPARE(kids.row(1).id, 22);

    // b moved to the end: {a, c, b}; the moveRows names the old places.
    t.top.kids = { &a, &c, &b };
    t.moved({}, 1, 1, {}, 3);
    EXPECT_COMPARE(kids.root().size(), (size_t)1);
    EXPECT_COMPARE(kids.root()[0], 2);
    EXPECT_COMPARE(kids.row(0).id, 21);

    // b itself goes: the top.
    t.top.kids.pop_back();
    t.removed({}, 2, 2);
    EXPECT2(kids.root().empty(), "back to the top");
    EXPECT_COMPARE(kids.count(), 2);
}

// ---- the smaller items --------------------------------------------------------

#include "dil/runtime/dil_flick.h"
#include "dil/runtime/dil_grab.h"
#include "dil/runtime/dil_model.h"
#include "dil/runtime/dil_navigator.h"
#include "dil/runtime/dil_settings.h"

#include <cstdio>

// A setting holding a NUL byte comes back whole (fputs stopped at it).
DIL_TEST(Minor1102g, a_setting_with_a_nul_byte_round_trips)
{
    const char* path = "framework-1102g-settings.txt";   // where the exe runs (build\...)
    std::remove(path);
    dil::settings::open(path);
    const std::string v("a\0b\\\n", 5);   // a NUL, a backslash and a line break
    dil::settings::set_string("probe.nul", v);
    dil::settings::flush();
    dil::settings::open(path);
    EXPECT_COMPARE(dil::settings::get_string("probe.nul", ""), v);
    dil::settings::clear();
    dil::settings::open(std::string());   // nothing of this probe's left for the next suite
    std::remove(path);
}

// A deep link's real is read strictly: no NaN, infinity, hex or spaces.
DIL_TEST(Minor1102g, a_link_real_is_read_strictly)
{
    double d = 0.0;
    float  f = 0.0f;
    EXPECT2(dil::nav_parse("1.5", d) && d == 1.5, "1.5");
    EXPECT2(dil::nav_parse("-2e3", d) && d == -2000.0, "-2e3");
    EXPECT2(dil::nav_parse(".5", f) && f == 0.5f, ".5");
    for (const char* bad : { "nan", "inf", "-inf", "0x10", " 1", "1 ", "1e", "", "-", "1e999" })
        EXPECT2(!dil::nav_parse(bad, d), bad);
    EXPECT2(!dil::nav_parse("1e39", f), "past a float");
}

namespace {

struct CountNotices : dil::ModelListener
{
    int n = 0;
    void model_inserted(int, int) override { ++n; }
    void model_removed(int, int) override { ++n; }
    void model_moved(int, int, int) override { ++n; }
    void model_changed(int, int, uint64_t) override { ++n; }
    void model_reset() override { ++n; }
    void model_gone(dil::ModelBase*) override {}
};

struct IdRows : dil::Model<int>
{
    std::vector<int>* v = nullptr;
    int count() const override { return (int)v->size(); }
    const int& row(int i) const override { return (*v)[(size_t)i]; }
};

} // namespace

// One row from the front to the back of a sorted list is one or two moves,
// not a move of every other row.
DIL_TEST(Minor1102g, reconcile_moves_only_the_rows_out_of_order)
{
    std::vector<int> map, next;
    for (int i = 0; i < 1000; ++i)
        map.push_back(i);
    next.assign(map.begin() + 1, map.end());
    next.push_back(0);
    IdRows       m;
    m.v = &map;
    CountNotices c;
    m.listen(&c);
    dil::reconcile_rows(m, map, next);
    m.unlisten(&c);
    EXPECT2(map == next, "the new order");
    EXPECT2(c.n <= 2, "a move or two");
}

// A bar and its Flickable each let go of the other as they go.
DIL_TEST(Minor1102g, a_bar_and_its_flickable_let_go_of_each_other)
{
    {
        auto* f   = new dil::Flickable();
        auto* bar = new dil::ScrollBar();
        bar->attach_to(*f, true);
        delete f;
        EXPECT2(bar->parent == nullptr, "the bar's parent is gone");
        delete bar;
    }
    {
        auto* f   = new dil::Flickable();
        auto* bar = new dil::ScrollBar();
        bar->attach_to(*f, true);
        delete bar;
        EXPECT2(!f->has_bar(true), "the Flickable's bar is gone");
        delete f;
    }
}

// A grab whose item goes before the frame's end fails instead of drawing it.
DIL_TEST(Minor1102g, a_grab_whose_item_goes_fails)
{
    Screen<ui::TapLong> s(opts1102g(100.0f, 100.0f));
    s.frames(1);
    auto* r = new dil::Rectangle();
    int   result = -1;
    dil::grab_to_file(*r, std::string("framework-1102g-grab.png"), 10.0f, 10.0f,
                      [&](bool ok) { result = ok ? 1 : 0; });
    delete r;
    s.frames(3);
    EXPECT_COMPARE(result, 0);
}
