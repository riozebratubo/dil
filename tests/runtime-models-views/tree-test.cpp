// Drives v9 stage 5's TreeView test screen, tests\runtime-models-views\tree-test.dil, frame by
// frame.
//
//   tests\runtime-models-views\screen-test.ps1 -Name tree-test
//
// No window and no GL. Scale is 1, so a dp is a px. Frames are 16 ms apart.
#include "tree-test.dil.h"

#include <stdio.h>

#include <string>
#include <vector>

namespace {

int failures = 0;
int checks   = 0;

void check(bool ok, const std::string& what)
{
    ++checks;
    if (!ok)
    {
        ++failures;
        printf("FAIL %s\n", what.c_str());
    }
}

void same(const std::string& got, const std::string& want, const std::string& what)
{
    check(got == want, what + " (got '" + got + "', want '" + want + "')");
}

const float kDt   = 0.016f;
double      g_now = 0.0;

template <class C>
void frame(C& s)
{
    g_now += kDt;
    dil::set_frame_time(kDt, g_now);
    dil::Frame f = dil::begin_region(dil::Rect{ 0.0f, 0.0f, 300.0f, 1000.0f }, 1.0f);
    s.build(f.ctx);
    dil::end(f);
}

template <class C>
void frames(C& s, int n)
{
    for (int i = 0; i < n; ++i)
        frame(s);
}

const std::vector<dil::Item*>& kids(dil::Item* it)
{
    static const std::vector<dil::Item*> none;
    const std::vector<dil::Item*>* k = it->child_list();
    return k ? *k : none;
}

std::string tree(dil::Item* it)
{
    if (!it)
        return "(none)";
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

template <class C>
dil::Item* child(C& s, size_t i)
{
    return kids(&s.root())[i];
}

template <class C>
void tap(C& s, const dil::Item* it)
{
    check(it != nullptr, "something to tap");
    if (!it)
        return;
    const dil::Rect r = it->frame;
    dil::input::press(1, r.x + 2.0f, r.y + r.h * 0.5f, g_now);
    frame(s);
    dil::input::release(1, r.x + 2.0f, r.y + r.h * 0.5f, g_now);
    frames(s, 3);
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

void recursive_list()
{
    ui::TreeTest s;
    Files        none;
    s.set_files(&none);
    frames(s, 3);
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

void tree_model()
{
    ui::TreeTest s;
    Files        files;
    files.top.push_back(file("bin"));
    files.top.push_back(file("etc", { file("hosts") }));
    s.set_files(&files);
    frames(s, 3);
    dil::TableView* t = static_cast<dil::TableView*>(child(s, 3));
    same(std::to_string(t->rows), "2", "the C++ tree's top level");
    same(tree(t->item_at_cell(0, 1)), "0etcfalse", "depth, display and expanded");

    // A node added at the top, by notice: the view follows.
    files.top.insert(files.top.begin(), file("app"));
    files.inserted({}, 0, 0);
    frames(s, 2);
    same(std::to_string(t->rows), "3", "three rows");
    same(tree(t->item_at_cell(0, 2)), "0etcfalse", "etc moved down");
}

} // namespace

int main()
{
    setvbuf(stdout, nullptr, _IONBF, 0);
    recursive_list();
    tree_model();
    printf("\n%d of %d checks passed\n", checks - failures, checks);
    return failures ? 1 : 0;
}
