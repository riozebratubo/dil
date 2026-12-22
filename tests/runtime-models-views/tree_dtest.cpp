// tree-test.dil driven through dil::test::Screen<T>
// instead of tree-test.cpp's hand-rolled frame()/tap(). Same screen, same
// checks, at the same scale (1.0) and frame step (16 ms).
//
//   .\tests\runtime-models-views\tree-dtest.ps1
#include "tree-test.dil.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <string>
#include <vector>

using dil::test::Screen;

namespace {

dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 300.0f;
    o.height = 1000.0f;
    o.scale  = 1.0f;
    o.dt     = 0.016f;
    return o;
}

void check(bool ok, const std::string& what)
{
    EXPECT2(ok, what);
}

void same(const std::string& got, const std::string& want, const std::string& what)
{
    check(got == want, what + " (got '" + got + "', want '" + want + "')");
}

std::string tree(dil::Item* it)
{
    if (!it)
        return "(none)";
    if (const dil::Text* t = dynamic_cast<dil::Text*>(it))
        return t->text;
    const std::vector<dil::Item*>* k = it->child_list();
    if (!k)
        return "#";
    std::string out = "[";
    bool first = true;
    for (dil::Item* c : *k)
    {
        out += (first ? "" : " ") + tree(c);
        first = false;
    }
    return out + "]";
}

const std::vector<dil::Item*>& kids(dil::Item* it)
{
    static const std::vector<dil::Item*> none;
    const std::vector<dil::Item*>* k = it->child_list();
    return k ? *k : none;
}

dil::Item* child(Screen<ui::TreeTest>& s, size_t i)
{
    return kids(&s.root())[i];
}

void tap(Screen<ui::TreeTest>& s, const dil::Item* it)
{
    check(it != nullptr, "something to tap");
    if (!it)
        return;
    const dil::Rect r = it->frame;
    s.tap(r.x + 2.0f, r.y + r.h * 0.5f);
}

// Column 0 of every row, as the view shows it.
std::string names(dil::TableView* t)
{
    std::string s;
    for (int r = 0; r < t->rows; ++r)
        s += (r ? "|" : "") + tree(t->item_at_cell(0, r));
    return s;
}

struct Files : dil::TreeModel<ui::File>
{
    struct N
    {
        ui::File       f;
        std::vector<N> kids;
    };
    std::vector<N> top;

    const std::vector<N>& list(const dil::TreePath& p) const
    {
        const std::vector<N>* v = &top;
        for (int i : p)
            v = &(*v)[(size_t)i].kids;
        return *v;
    }
    int child_count(const dil::TreePath& p) const override { return (int)list(p).size(); }
    const ui::File& node(const dil::TreePath& p) const override
    {
        dil::TreePath parent(p.begin(), p.end() - 1);
        return list(parent)[(size_t)p.back()].f;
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

DIL_TEST(Tree, recursive_list)
{
    Screen<ui::TreeTest> s(opts());
    Files                 none;
    s->set_files(&none);
    s.frames(3);
    dil::TableView* t    = static_cast<dil::TableView*>(child(s, 1));
    dil::Item*      btns = child(s, 2);

    same(std::to_string(t->rows) + "x" + std::to_string(t->columns), "2x2", "two top-level nodes, two columns");
    same(names(t), "[+0 docs]|[.0 music]", "collapsed, docs has children");
    same(tree(t->item_at_cell(1, 0)), "[3]", "the size column: no tree marks");

    tap(s, t->item_at_cell(0, 0));
    same(names(t), "[-0 docs]|[.1 a.txt]|[+1 old]|[.0 music]", "docs toggled open by its cell");

    tap(s, kids(btns)[0]);
    same(names(t), "[-0 docs]|[.1 a.txt]|[-1 old]|[.2 c.txt]|[.0 music]", "expandRecursively()");

    tap(s, kids(btns)[3]);
    same(tree(child(s, 0)), "true 1 false", "isExpanded, depth and hasChildren");

    // The list changed: the rows follow, keeping what was open.
    tap(s, kids(btns)[2]);
    same(names(t), "[-0 docs]|[.1 a.txt]|[-1 old]|[.2 c.txt]|[.1 new]|[.0 music]", "a child added to docs");

    tap(s, kids(btns)[1]);
    same(names(t), "[+0 docs]|[.0 music]", "collapseRecursively()");
    tap(s, t->item_at_cell(0, 0));
    same(names(t), "[-0 docs]|[.1 a.txt]|[+1 old]|[.1 new]|[.0 music]", "and old stayed collapsed");
}

DIL_TEST(Tree, tree_model)
{
    Screen<ui::TreeTest> s(opts());
    Files                 files;
    files.top.push_back(file("bin"));
    files.top.push_back(file("etc", { file("hosts") }));
    s->set_files(&files);
    s.frames(3);
    dil::TableView* t = static_cast<dil::TableView*>(child(s, 3));
    same(std::to_string(t->rows), "2", "the C++ tree's top level");
    same(tree(t->item_at_cell(0, 1)), "0etcfalse", "depth, display and expanded");

    // A node added at the top, by notice: the view follows.
    files.top.insert(files.top.begin(), file("app"));
    files.inserted({}, 0, 0);
    s.frames(2);
    same(std::to_string(t->rows), "3", "three rows");
    same(tree(t->item_at_cell(0, 2)), "0etcfalse", "etc moved down");
}
