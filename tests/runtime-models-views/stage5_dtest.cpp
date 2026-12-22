// stage5-test.dil driven the same way stage5-test.cpp's
// own hand-rolled frame()/tap() did, just registered as DIL_TESTs.
//
// This one could NOT be ported onto dil::test::Screen<T>: stage5-test.dil
// declares a property named `up` (an Item.up handler alias, from before
// dilc's reserved-name rule -- the same class of finding stage T1 already
// disclosed for dil/README.md:1787). The dilc build this session's other
// v9 ports use (build\arm64-v8a-demo, 2026-09-26) refuses it outright:
//
//   stage5-test.dil:35:5: error: 'up' cannot be the name of a property...
//
// tests\runtime-models-views\screen-test.ps1/all-suites.ps1 still pass today only because
// they point at build\arm64-v8a\dilc-host\bin\dilc.exe, a binary from
// 2026-09-25 11:44 -- a day older, predating whatever change added that
// check. This is a real, pre-existing incompatibility in the fixture,
// exposed by porting it, not introduced by the port; per stage T1's own
// precedent with the README, it is disclosed here rather than "fixed" by
// editing the original .dil. This port therefore compiled stage5-test.dil
// with that SAME older dilc (the raw approach below needs no
// --test-hooks/DIL_TEST_HOOKS reflection tables, so the older binary was
// otherwise fine for it).
//
// 2026-09-30: no longer. Incremental layout makes generated code tell the
// runtime what it changed (dil::relayout()), so code from an older dilc lays
// out wrong against today's runtime. The property is now `ascendingUp`, and
// the fixture compiles with the current dilc.
//
//   .\tests\runtime-models-views\stage5-dtest.ps1
#include "stage5-test.dil.h"

#include "dil/test/dil_test.h"

#include <string>
#include <vector>

namespace {

void check(bool ok, const std::string& what)
{
    EXPECT2(ok, what);
}

void same(const std::string& got, const std::string& want, const std::string& what)
{
    check(got == want, what + " (got '" + got + "', want '" + want + "')");
}

const float kDt   = 0.010f;
double      g_now = 0.0;

void frame(ui::Stage5Test& s)
{
    g_now += kDt;
    dil::set_frame_time(kDt, g_now);
    dil::Frame f = dil::begin_region(dil::Rect{ 0.0f, 0.0f, 600.0f, 1600.0f }, 1.0f);
    s.build(f.ctx);
    dil::end(f);
}

const std::vector<dil::Item*>& kids(dil::Item* it)
{
    static const std::vector<dil::Item*> none;
    const std::vector<dil::Item*>* k = it->child_list();
    return k ? *k : none;
}

std::string tree(dil::Item* it)
{
    if (const dil::Text* t = dynamic_cast<dil::Text*>(it))
        return t->text;
    if (!it->child_list())
        return "#";
    std::string out = "[";
    bool first = true;
    for (dil::Item* k : kids(it))
    {
        out += (first ? "" : " ") + tree(k);
        first = false;
    }
    return out + "]";
}

dil::Item* child(ui::Stage5Test& s, size_t i)
{
    return kids(&s.root())[i];
}

void tap(ui::Stage5Test& s, dil::Item* it)
{
    const dil::Rect r = it->frame;
    dil::input::press(1, r.x + 1.0f, r.y + r.h * 0.5f, g_now);
    frame(s);
    dil::input::release(1, r.x + 1.0f, r.y + r.h * 0.5f, g_now);
    frame(s);
    frame(s);
}

std::string rows_of(dil::ListView* v)
{
    std::string s = "[";
    for (int r = 0; r < v->rows; ++r)
        if (dil::Item* it = v->item_at_index(r))
            s += (s.size() > 1 ? " " : "") + tree(it);
    return s + "]";
}

} // namespace

DIL_TEST(Stage5, sort_filter)
{
    ui::Stage5Test s;
    frame(s);
    frame(s);
    dil::Item* sorted  = child(s, 1);
    dil::Item* buttons = child(s, 3);
    same(tree(sorted), "[cat17 bob33 dan40]", "by age, sixteen and over");
    same(tree(child(s, 2)), "3 first cat from 2", "count, get and mapToSource in a binding");
    same(tree(child(s, 4)), "[bob cat dan]", "a SortFilterModel over another, by name");
    dil::Item* bob = kids(sorted)[1];

    tap(s, kids(buttons)[0]);
    same(tree(sorted), "[bob33 cat17 dan40]", "sortBy changed to name");
    tap(s, kids(buttons)[1]);
    same(tree(sorted), "[dan40 bob33 cat17]", "by age, descending");

    // What the filter reads changing: rows go, the rest stay.
    tap(s, kids(buttons)[2]);
    same(tree(sorted), "[dan40 bob33]", "the bar raised to thirty");
    same(tree(child(s, 4)), "[bob dan]", "and the chained one follows");
    check(kids(sorted)[1] == bob || tree(kids(sorted)[1]) == "bob33", "bob's copy kept");

    // The source changing.
    tap(s, kids(buttons)[3]);
    same(tree(sorted), "[dan40 eve35 bob33]", "an appended row lands in order");
    tap(s, kids(buttons)[4]);
    same(tree(sorted), "[amy70 dan40 eve35 bob33]", "a row that passes now comes in where it sorts");
    same(tree(child(s, 2)), "4 first amy from 1", "the binding follows");
    tap(s, kids(buttons)[5]);
    same(tree(child(s, 0)), "row 0 is source 1, source 0 is row 1", "mapToSource and mapFromSource");
    same(tree(child(s, 4)), "[amy bob dan eve]", "the chained view sees it all");
}

DIL_TEST(Stage5, delegate_model)
{
    ui::Stage5Test s;
    frame(s);
    frame(s);
    dil::Item* picked  = child(s, 5);
    dil::Item* buttons = child(s, 7);
    same(tree(picked), "[dan0 amy1 cat2 bob3]", "every row, none selected");
    same(tree(child(s, 6)), "0/4/4 showing 4 first ", "counts, and no first selected row");

    tap(s, kids(picked)[1]);
    tap(s, kids(picked)[3]);
    same(tree(picked), "[dan0 amy*1 cat2 bob*3]", "amy and bob selected by tapping");
    same(tree(child(s, 6)), "2/4/4 showing 4 first amy", "the selected group's count and first row");

    tap(s, kids(buttons)[0]);
    same(tree(picked), "[amy*1 bob*3]", "filterOnGroup worked out while running: selected");
    same(tree(child(s, 6)), "2/4/4 showing 2 first amy", "count is what is shown");

    tap(s, kids(picked)[0]);
    same(tree(picked), "[bob*3]", "amy deselected leaves the view");
    same(tree(child(s, 6)), "1/4/4 showing 1 first bob", "and the counts follow");

    tap(s, kids(buttons)[2]);
    same(tree(picked), "[dan*0 amy*1 cat*2 bob*3]", "addGroups over items: all selected");
    tap(s, kids(buttons)[1]);
    same(tree(picked), "[]", "remove(0, count): none");
    same(tree(child(s, 6)), "0/4/4 showing 0 first ", "none selected");

    tap(s, kids(buttons)[0]);
    same(tree(picked), "[dan0 amy1 cat2 bob3]", "back to items");
    tap(s, kids(buttons)[3]);
    same(tree(child(s, 6)), "0/3/4 showing 4 first ", "removeGroups: dan hidden");
    tap(s, kids(buttons)[4]);
    same(tree(picked), "[dan0 amy1 cat2 bob*3]", "addGroups(2, \"selected\") on shown: its third, bob");
    tap(s, kids(buttons)[5]);
    same(tree(picked), "[dan0 amy1 cat2 bob3]", "setGroups on selected: bob now shown only");
    same(tree(child(s, 6)), "0/3/4 showing 4 first ", "bob stayed shown");

    // The source changing: a new row joins shown, which includes by default.
    tap(s, kids(child(s, 3))[3]);
    same(tree(picked), "[dan0 amy1 cat2 bob3 eve4]", "an appended row");
    same(tree(child(s, 6)), "0/4/5 showing 5 first ", "joined shown, not selected");
    same(tree(child(s, 8)), "[dan amy cat bob eve]", "a Repeater's DelegateModel written in place");
}

DIL_TEST(Stage5, delegate_view)
{
    ui::Stage5Test s;
    frame(s);
    frame(s);
    dil::ListView* v = static_cast<dil::ListView*>(child(s, 9));
    same(rows_of(v), "[[0:dan:0:0] [1:amy:1:1] [2:cat:2:2] [3:bob:3:3]]", "a ListView over a DelegateModel");
    same(tree(child(s, 10)), "4 kept of 4; first dan", "its group, by id");

    tap(s, v->item_at_index(1));
    frame(s);
    same(rows_of(v), "[[0:dan:0:0] [1:cat:1:2] [2:bob:2:3]]", "amy left kept, and the view");
    same(tree(child(s, 10)), "3 kept of 4; first dan", "the count follows");
    tap(s, v->item_at_index(0));
    frame(s);
    same(rows_of(v), "[[0:cat:0:2] [1:bob:1:3]]", "and dan");
    same(tree(child(s, 10)), "2 kept of 4; first cat", "first is cat");
}
