// TreeView's current row, selection, expanded/collapsed signals, expandToPath,
// rootPath, expandKey, and nodes moved in a tree<T>, 2026-10-04.
//
//   .\tests\regress\dtest-run.ps1 -Dir tree-1004 -Dil tree-1004.dil -Cpp tree_1004_dtest.cpp
#include "tree-1004.dil.h"

#include "dil/runtime/dil_keycodes.h"
#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <algorithm>
#include <string>
#include <vector>

using dil::test::Screen;
namespace K = dil::keys;

namespace {

using S = Screen<ui::Tree1004>;

dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 300.0f;
    o.height = 600.0f;
    o.scale  = 1.0f;
    return o;
}

std::string text_of(dil::Item* it)
{
    if (!it)
        return "(none)";
    if (const dil::Text* t = dynamic_cast<dil::Text*>(it))
        return t->text;
    const std::vector<dil::Item*>* k = it->child_list();
    if (!k)
        return "#";
    std::string out;
    for (dil::Item* c : *k)
        out += text_of(c);
    return out;
}

// Column 0 of every row, as the view shows it.
std::string names(dil::TableView* t)
{
    std::string s;
    for (int r = 0; r < t->rows; ++r)
        s += (r ? "|" : "") + text_of(t->item_at_cell(0, r));
    return s;
}

dil::TableView* view(S& s, const char* id)
{
    return s.find(std::string("#") + id).as<dil::TableView>();
}

// A C++ tree the test can move nodes in.
struct Files : dil::TreeModel<ui::File>
{
    struct N
    {
        ui::File       f;
        std::vector<N> kids;
    };
    std::vector<N> top;

    std::vector<N>& list_at(const dil::TreePath& p)
    {
        std::vector<N>* v = &top;
        for (int i : p)
            v = &(*v)[(size_t)i].kids;
        return *v;
    }
    const std::vector<N>& list(const dil::TreePath& p) const { return const_cast<Files*>(this)->list_at(p); }
    int child_count(const dil::TreePath& p) const override { return (int)list(p).size(); }
    const ui::File& node(const dil::TreePath& p) const override
    {
        dil::TreePath parent(p.begin(), p.end() - 1);
        return list(parent)[(size_t)p.back()].f;
    }

    // As the moveRows: coordinates before the move.
    void move(const dil::TreePath& from, int first, int last, const dil::TreePath& to, int child)
    {
        const int k = last - first + 1;
        std::vector<N>& src = list_at(from);
        std::vector<N>  block(src.begin() + first, src.begin() + last + 1);
        src.erase(src.begin() + first, src.begin() + last + 1);
        dil::TreePath dest = to;
        const size_t  d    = from.size();
        if (dest.size() > d && std::equal(from.begin(), from.end(), dest.begin()) && dest[d] > last)
            dest[d] -= k;
        const int at = (to == from && child > last) ? child - k : child;
        std::vector<N>& dst = list_at(dest);
        dst.insert(dst.begin() + at, block.begin(), block.end());
        moved(from, first, last, to, child);
    }
};

Files::N file(const char* name, std::vector<Files::N> kids = {})
{
    Files::N n;
    n.f.name = name;
    n.kids   = std::move(kids);
    return n;
}

} // namespace

DIL_TEST(Tree1004, expanded_and_collapsed_are_said_once_per_call)
{
    S s(opts());
    EXPECT2(s.settle(), "the screen settles");
    dil::TableView* t = view(s, "tree");
    EXPECT_COMPARE(names(t), std::string("+0a|+0b|.0c"));

    s.call_with([](ui::Tree1004& x, const dil::Ctx& c) { x.fn_open(c, 0); });
    EXPECT_COMPARE(names(t), std::string("-0a|+1a1|.1a2|+0b|.0c"));
    EXPECT_COMPARE((int)s->expN(), 1);
    EXPECT_COMPARE((int)s->expRow(), 0);
    EXPECT_COMPARE((int)s->expDepth(), 1);

    s.call_with([](ui::Tree1004& x, const dil::Ctx& c) { x.fn_open(c, 0); });   // already open: no news
    EXPECT_COMPARE((int)s->expN(), 1);

    s.call_with([](ui::Tree1004& x, const dil::Ctx& c) { x.fn_close(c, 0); });
    EXPECT_COMPARE((int)s->colN(), 1);
    EXPECT_COMPARE((int)s->colRow(), 0);
    EXPECT2(!s->colRec(), "not recursively");

    s.call_with([](ui::Tree1004& x, const dil::Ctx& c) { x.fn_all(c); });
    EXPECT_COMPARE((int)s->expN(), 2);
    EXPECT_COMPARE((int)s->expRow(), -1);
    EXPECT_COMPARE((int)s->expDepth(), -1);
    EXPECT_COMPARE(names(t), std::string("-0a|-1a1|.2a1x|.1a2|-0b|.1b1|.0c"));

    s.call_with([](ui::Tree1004& x, const dil::Ctx& c) { x.fn_none(c); });
    EXPECT_COMPARE((int)s->colN(), 2);
    EXPECT2(s->colRec(), "recursively");
    EXPECT_COMPARE(names(t), std::string("+0a|+0b|.0c"));
}

DIL_TEST(Tree1004, the_arrow_keys_open_close_and_climb)
{
    S s(opts());
    EXPECT2(s.settle(), "the screen settles");
    dil::TableView* t = view(s, "tree");

    s.tap(10.0f, 10.0f);   // row 0, a
    EXPECT_COMPARE(names(t), std::string("S+0a|+0b|.0c"));

    s.key(K::Key_Right);   // opens it
    EXPECT_COMPARE(names(t), std::string("S-0a|+1a1|.1a2|+0b|.0c"));
    EXPECT_COMPARE((int)s->expN(), 1);

    s.key(K::Key_Right);   // open already: the first child
    EXPECT_COMPARE(names(t), std::string("-0a|S+1a1|.1a2|+0b|.0c"));

    s.key(K::Key_Left);    // a1 is closed: its parent
    EXPECT_COMPARE(names(t), std::string("S-0a|+1a1|.1a2|+0b|.0c"));

    s.key(K::Key_Left);    // a is open: closes
    EXPECT_COMPARE(names(t), std::string("S+0a|+0b|.0c"));
    EXPECT_COMPARE((int)s->colN(), 1);
}

// What is selected is a node: rows opened above it move it down.
DIL_TEST(Tree1004, selection_stays_on_its_node_as_rows_open_above)
{
    S s(opts());
    EXPECT2(s.settle(), "the screen settles");
    dil::TableView* t = view(s, "tree");

    s.tap(10.0f, 50.0f);   // row 2: c
    EXPECT_COMPARE(names(t), std::string("+0a|+0b|S.0c"));
    s.call_with([](ui::Tree1004& x, const dil::Ctx& c) { x.fn_open(c, 0); });
    EXPECT_COMPARE(names(t), std::string("-0a|+1a1|.1a2|+0b|S.0c"));
    s.call_with([](ui::Tree1004& x, const dil::Ctx& c) { x.fn_close(c, 0); });
    EXPECT_COMPARE(names(t), std::string("+0a|+0b|S.0c"));
}

DIL_TEST(Tree1004, expand_to_path_opens_what_is_above_a_node)
{
    S s(opts());
    EXPECT2(s.settle(), "the screen settles");
    dil::TableView* t = view(s, "tree");

    s.call_with([](ui::Tree1004& x, const dil::Ctx& c) { x.fn_toPath(c, 0, 1); });   // a2, under a
    EXPECT_COMPARE(names(t), std::string("-0a|+1a1|.1a2|+0b|.0c"));
    EXPECT_COMPARE((int)s->expN(), 1);
    s.call_with([](ui::Tree1004& x, const dil::Ctx& c) { x.fn_toPath(c, 0, 1); });   // shows already
    EXPECT_COMPARE((int)s->expN(), 1);
}

DIL_TEST(Tree1004, root_path_shows_the_children_of_a_node)
{
    S s(opts());
    EXPECT2(s.settle(), "the screen settles");
    dil::TableView* t = view(s, "tree");

    s.call_with([](ui::Tree1004& x, const dil::Ctx& c) { x.fn_setRoot(c, 0); });
    s.settle();
    EXPECT_COMPARE(names(t), std::string("+0a1|.0a2"));   // depths from the new top

    s.call_with([](ui::Tree1004& x, const dil::Ctx& c) { x.fn_open(c, 0); });
    EXPECT_COMPARE(names(t), std::string("-0a1|.1a1x|.0a2"));

    s.call_with([](ui::Tree1004& x, const dil::Ctx& c) { x.fn_wholeTree(c); });
    s.settle();
    EXPECT_COMPARE(names(t), std::string("+0a|+0b|.0c"));
}

// The list is replaced -- sorted the other way, here -- and a node whose key
// is the same is as open as it was; without expandKey it would be the node that
// is now where that one was.
DIL_TEST(Tree1004, expand_key_follows_a_node_through_a_replaced_list)
{
    S s(opts());
    EXPECT2(s.settle(), "the screen settles");
    dil::TableView* keyed = view(s, "keyed");
    dil::TableView* plain = view(s, "tree");

    s.call_with([](ui::Tree1004& x, const dil::Ctx& c) { x.fn_openKeyed(c, 0); });   // a
    s.call_with([](ui::Tree1004& x, const dil::Ctx& c) { x.fn_open(c, 0); });
    EXPECT_COMPARE(names(keyed), std::string("-0a|+1a1|.1a2|+0b|.0c"));

    s.call_with([](ui::Tree1004& x, const dil::Ctx& c) { x.fn_reorder(c); });
    s.settle();
    EXPECT_COMPARE(names(keyed), std::string(".0c|+0b|-0a|+1a1|.1a2"));   // a, open, in its new place
    EXPECT_COMPARE(names(plain), std::string(".0c|+0b|+0a"));              // by position: c, and it has no children
}

DIL_TEST(Tree1004, a_moved_node_stays_open_with_what_is_open_under_it)
{
    S s(opts());
    Files f;
    f.top.push_back(file("x", { file("x1"), file("x2") }));
    f.top.push_back(file("y", { file("y1") }));
    f.top.push_back(file("z"));
    s->set_files(&f);
    s.frames(3);
    dil::TableView* t = view(s, "moving");

    s.call_with([](ui::Tree1004& x, const dil::Ctx& c) { x.fn_openMoving(c, 0); });
    s.call_with([](ui::Tree1004& x, const dil::Ctx& c) { x.fn_openMoving(c, 3); });   // y, after x's rows
    EXPECT_COMPARE(names(t), std::string("-0x|.1x1|.1x2|-0y|.1y1|.0z"));

    // x goes after y, at the top level.
    f.move({}, 0, 0, {}, 2);
    s.frames(3);
    EXPECT_COMPARE(names(t), std::string("-0y|.1y1|-0x|.1x1|.1x2|.0z"));

    // x1 goes under y, last.
    f.move({ 1 }, 0, 0, { 0 }, 1);
    s.frames(3);
    EXPECT_COMPARE(names(t), std::string("-0y|.1y1|.1x1|-0x|.1x2|.0z"));

    // y goes into z, which is closed: its rows leave the view, and z is a
    // parent now.
    f.move({}, 0, 0, { 2 }, 0);
    s.frames(3);
    EXPECT_COMPARE(names(t), std::string("-0x|.1x2|+0z"));

    // Open z: y is as open as it was.
    s.call_with([](ui::Tree1004& x, const dil::Ctx& c) { x.fn_openMoving(c, 2); });
    EXPECT_COMPARE(names(t), std::string("-0x|.1x2|-0z|-1y|.2y1|.2x1"));
}
