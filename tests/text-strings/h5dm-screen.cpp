// Drives tests\text-strings\h5dm-screen.dil (DelegateModel).
//
//   tests\text-strings\screen-test.ps1 -Name h5dm-screen
#include <stdio.h>

#include <string>

#include "h5dm-screen.dil.h"
#include "dil/runtime/dil_tree.h"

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

void same(long long got, long long want, const std::string& what)
{
    check(got == want, what + " (got " + std::to_string(got) + ", want " + std::to_string(want) + ")");
}

// a, b at the top; a holds a1, a2, a3.
struct Files : dil::TreeModel<ui::Node>
{
    ui::Node top[2], kids[3];
    Files()
    {
        top[0].name  = "a";
        top[1].name  = "b";
        kids[0].name = "a1";
        kids[1].name = "a2";
        kids[2].name = "a3";
    }
    int child_count(const dil::TreePath& p) const override
    {
        if (p.empty())
            return 2;
        return p.size() == 1 && p[0] == 0 ? 3 : 0;
    }
    const ui::Node& node(const dil::TreePath& p) const override
    {
        return p.size() == 1 ? top[p[0]] : kids[p[1]];
    }
};

const float kDt   = 0.016f;
double      g_now = 0.0;

void frame(ui::H5dmScreen& s)
{
    g_now += kDt;
    dil::set_frame_time(kDt, g_now);
    dil::Frame f = dil::begin_region(dil::Rect{ 0.0f, 0.0f, 300.0f, 400.0f }, 1.0f);
    s.build(f.ctx);
    dil::end(f);
}

template <class F>
void call(ui::H5dmScreen& s, F fn)
{
    g_now += kDt;
    dil::set_frame_time(kDt, g_now);
    dil::Frame f = dil::begin_region(dil::Rect{ 0.0f, 0.0f, 300.0f, 400.0f }, 1.0f);
    s.build(f.ctx);
    fn(f.ctx);
    dil::end(f);
}

} // namespace

int main()
{
    Files          files;
    ui::H5dmScreen s;
    s.set_files(&files);
    for (int i = 0; i < 3; ++i)
        frame(s);

    same(s.tCount(), 4, "items.count");
    same(s.tChosen(), 0, "the selected group starts empty");
    same(s.tPersisted(), 0, "persistedItems starts empty");
    same(s.tNames(), 4, "parts: the names view has every row");
    same(s.tAges(), 4, "parts: so has the ages view");
    same(s.tTreeCount(), 2, "rootIndex []: the tree's top level");
    same(s.tTreeFirst(), "a", "...whose first is a");

    call(s, [&](const dil::Ctx& c) { s.fn_run(c); });
    for (int i = 0; i < 2; ++i)
        frame(s);
    same(s.log(), "Tom:1:false;true:0:items+selected;Ada;New:true:2;Ada:false:4;made;",
         "get(i) as an item object, addGroups, move, insert, resolve, create");
    same(s.selChanges(), 3, "the selected group's onChanged: joined, the unresolved row in and out");
    same(s.lastInserted(), 0, "...with where the row went in");
    same(s.tPersisted(), 1, "create() put the row in persistedItems");
    same(s.tViewCount(), s.tCount(), "a view over dm has as many rows as items after move(): none twice");

    call(s, [&](const dil::Ctx& c) { s.fn_openFirst(c); });
    for (int i = 0; i < 2; ++i)
        frame(s);
    same(s.tTreeCount(), 3, "rootIndex: modelIndex(0) shows a's children");
    same(s.tTreeFirst(), "a1", "...a1 first");
    call(s, [&](const dil::Ctx& c) { s.fn_goUp(c); });
    for (int i = 0; i < 2; ++i)
        frame(s);
    same(s.tTreeCount(), 2, "parentModelIndex() goes back to the top");

    printf("%d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
