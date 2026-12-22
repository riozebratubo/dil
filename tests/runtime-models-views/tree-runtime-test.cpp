// v9 stage 5: dil::TreeRows over a TreeModel written by hand and over a
// ListTree of recursive structs, with a listener writing down every notice the
// rows give, so expanding, collapsing and following the tree's changes are
// checked on their own.
//
//   tests\runtime-models-views\runtime-test.ps1 -Name tree-runtime-test
#include "dil/runtime/dil.h"
#include "dil/runtime/dil_tree.h"

#include <stdio.h>

#include <algorithm>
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

struct Node
{
    std::string       name;
    std::vector<Node> children;
};

Node n(const char* name, std::vector<Node> kids = {})
{
    Node x;
    x.name     = name;
    x.children = std::move(kids);
    return x;
}

// A tree app code owns: the same Nodes, with notices given by hand.
struct Files : dil::TreeModel<Node>
{
    std::vector<Node> top;

    const std::vector<Node>* list(const dil::TreePath& p) const
    {
        const std::vector<Node>* v = &top;
        for (int i : p)
            v = &(*v)[(size_t)i].children;
        return v;
    }
    int child_count(const dil::TreePath& p) const override { return (int)list(p)->size(); }
    const Node& node(const dil::TreePath& p) const override
    {
        dil::TreePath parent(p.begin(), p.end() - 1);
        return (*list(parent))[(size_t)p.back()];
    }
    std::vector<Node>& edit(const dil::TreePath& p) { return const_cast<std::vector<Node>&>(*list(p)); }
};

class Log : public dil::ModelListener
{
public:
    explicit Log(dil::ModelBase& m) : m_(m) { m_.listen(this); }
    ~Log() { m_.unlisten(this); }

    void model_inserted(int f, int l) override { note("+" + std::to_string(f) + "-" + std::to_string(l)); }
    void model_removed(int f, int l) override { note("-" + std::to_string(f) + "-" + std::to_string(l)); }
    void model_moved(int, int, int) override { note("m"); }
    void model_changed(int f, int, uint64_t) override { note("c" + std::to_string(f)); }
    void model_reset() override { note("r"); }
    void model_gone(dil::ModelBase*) override { note("gone"); }

    std::string take()
    {
        std::string s = text;
        text.clear();
        return s;
    }
    std::string text;

private:
    void note(const std::string& s) { text += (text.empty() ? "" : " ") + s; }
    dil::ModelBase& m_;
};

// The rows as "name/depth", with + for expanded and * for has children.
std::string rows(const dil::TreeRows<Node>& t)
{
    std::string s;
    for (int i = 0; i < t.count(); ++i)
        s += (i ? " " : "") + t.row(i).name + "/" + std::to_string(t.depth(i)) + (t.is_expanded(i) ? "+" : "") +
             (t.has_children(i) ? "*" : "");
    return s;
}

std::vector<Node> sample()
{
    return { n("docs", { n("a.txt"), n("b.txt"), n("old", { n("c.txt") }) }), n("music"), n("src", { n("main.cpp") }) };
}

void flattening()
{
    Files f;
    f.top = sample();
    dil::TreeRows<Node> t;
    t.set_source(&f);
    Log log(t);
    same(rows(t), "docs/0* music/0 src/0*", "the top level, collapsed");

    t.expand(0);
    same(rows(t), "docs/0+* a.txt/1 b.txt/1 old/1* music/0 src/0*", "docs expanded");
    same(log.take(), "c0 +1-3", "its row changed, and its children inserted after it");

    t.expand(3);
    same(rows(t), "docs/0+* a.txt/1 b.txt/1 old/1+* c.txt/2 music/0 src/0*", "old expanded inside it");
    t.collapse(0);
    same(rows(t), "docs/0* music/0 src/0*", "docs collapsed: everything under it goes");
    same(log.take(), "c3 +4-4 c0 -1-4", "one removal of all four");
    t.expand(0);
    same(rows(t), "docs/0+* a.txt/1 b.txt/1 old/1+* c.txt/2 music/0 src/0*", "old still expanded inside it");
    log.take();

    t.toggle_expanded(6);
    same(rows(t), "docs/0+* a.txt/1 b.txt/1 old/1+* c.txt/2 music/0 src/0+* main.cpp/1", "toggled open");
    t.collapse_recursively(-1);
    same(rows(t), "docs/0* music/0 src/0*", "everything collapsed");
    t.expand(0);
    same(rows(t), "docs/0+* a.txt/1 b.txt/1 old/1* music/0 src/0*", "collapsed recursively: old too");
    t.collapse(0);
    t.expand_recursively(-1);
    same(rows(t), "docs/0+* a.txt/1 b.txt/1 old/1+* c.txt/2 music/0 src/0+* main.cpp/1", "every level");
    t.collapse_recursively(-1);
    t.expand_recursively(0, 1);
    same(rows(t), "docs/0+* a.txt/1 b.txt/1 old/1* music/0 src/0*", "one level below docs");
}

void following()
{
    Files f;
    f.top = sample();
    dil::TreeRows<Node> t;
    t.set_source(&f);
    t.expand(0);
    t.expand(3);   // old
    Log log(t);

    // A child inserted in docs, before old: rows after it move, old stays open.
    f.edit({ 0 }).insert(f.edit({ 0 }).begin() + 1, n("new.txt"));
    f.inserted({ 0 }, 1, 1);
    same(rows(t), "docs/0+* a.txt/1 new.txt/1 b.txt/1 old/1+* c.txt/2 music/0 src/0*", "inserted in place");
    same(log.take(), "+2-2", "one insert");
    same(std::to_string(t.row_of({ 0, 3 })), "4", "old's path moved to {0, 3}");

    // A node inserted under a collapsed one: nothing shows, but it has children now.
    f.edit({ 1 }).push_back(n("song.mp3"));
    f.inserted({ 1 }, 0, 0);
    same(rows(t), "docs/0+* a.txt/1 new.txt/1 b.txt/1 old/1+* c.txt/2 music/0* src/0*", "music has children now");
    same(log.take(), "c6", "only its row changed");

    // A top-level node inserted first: everything moves down, docs stays open.
    f.top.insert(f.top.begin(), n("bin"));
    f.inserted({}, 0, 0);
    same(rows(t), "bin/0 docs/0+* a.txt/1 new.txt/1 b.txt/1 old/1+* c.txt/2 music/0* src/0*", "a new first row");
    same(log.take(), "+0-0", "inserted at the top");

    // old removed, with what was under it.
    f.edit({ 1 }).erase(f.edit({ 1 }).begin() + 3);
    f.removed({ 1 }, 3, 3);
    same(rows(t), "bin/0 docs/0+* a.txt/1 new.txt/1 b.txt/1 music/0* src/0*", "old and c.txt gone");
    same(log.take(), "-5-6 c1", "removed together, and docs told");

    // A changed node.
    f.edit({ 1 })[0].name = "A.TXT";
    f.changed({ 1, 0 }, 1);
    same(log.take(), "c2", "a change where it shows");
    same(rows(t), "bin/0 docs/0+* A.TXT/1 new.txt/1 b.txt/1 music/0* src/0*", "renamed");

    // A reset keeps what was expanded, where it still exists.
    f.reset();
    same(rows(t), "bin/0 docs/0+* A.TXT/1 new.txt/1 b.txt/1 music/0* src/0*", "a reset keeps docs open");
}

void list_tree()
{
    std::vector<Node> top = sample();
    dil::ListTree<Node> src;
    src.children = [](const Node& r) -> const std::vector<Node>& { return r.children; };
    src.set(&top);
    dil::TreeRows<Node> t;
    t.set_source(&src);
    same(rows(t), "docs/0* music/0 src/0*", "a list of recursive structs");
    t.expand_recursively(-1);
    same(rows(t), "docs/0+* a.txt/1 b.txt/1 old/1+* c.txt/2 music/0 src/0+* main.cpp/1", "all of it");
    same(t.row(4).name, "c.txt", "row 4 is c.txt");

    // The list changed: set again, a reset. What is expanded is kept by path, so
    // docs and src stay open, and old -- {0, 2} before, {0, 1} now -- does not.
    top[2].children.push_back(n("util.cpp"));
    top[0].children.erase(top[0].children.begin());
    src.set(&top);
    same(rows(t), "docs/0+* b.txt/1 old/1* music/0 src/0+* main.cpp/1 util.cpp/1", "rebuilt, by path");

    // The tree going away empties the rows.
    {
        dil::TreeRows<Node> u;
        {
            Files gone;
            gone.top = sample();
            u.set_source(&gone);
            same(std::to_string(u.count()), "3", "three rows");
        }
        same(std::to_string(u.count()), "0", "the tree destroyed: none");
    }
}

// Random inserts, removes, moves, expands and collapses. After each, the rows
// are the nodes that show, depth first -- so their paths are in order, which
// row_of()'s binary search relies on -- and row_of() finds every one of them.
unsigned g_seed = 21;
int rnd(int n)
{
    g_seed = g_seed * 1103515245u + 12345u;
    return n <= 0 ? 0 : (int)((g_seed >> 8) % (unsigned)n);
}

Node random_node(int depth)
{
    Node x = n("x");
    if (depth < 3)
        for (int k = rnd(3); k > 0; --k)
            x.children.push_back(random_node(depth + 1));
    return x;
}

dil::TreePath somewhere(const Files& f)
{
    dil::TreePath p;
    while (f.child_count(p) > 0 && rnd(3) != 0)
        p.push_back(rnd(f.child_count(p)));
    return p;
}

// The rows there should be: a node's children follow it when its row is expanded.
void shown(const dil::TreeRows<Node>& t, const Files& f, const dil::TreePath& node, std::vector<dil::TreePath>& out)
{
    for (int i = 0; i < f.child_count(node); ++i)
    {
        dil::TreePath c = node;
        c.push_back(i);
        const int row = (int)out.size();
        out.push_back(c);
        if (row < t.count() && t.path_of(row) == c && t.is_expanded(row))
            shown(t, f, c, out);
    }
}

void random_changes()
{
    int bad = 0, steps = 0;
    for (int round = 0; round < 60; ++round)
    {
        Files f;
        for (int k = 1 + rnd(5); k > 0; --k)
            f.top.push_back(random_node(0));
        dil::TreeRows<Node> t;
        t.set_source(&f);
        for (int step = 0; step < 60; ++step, ++steps)
        {
            const int op = rnd(9);
            if (op == 0)
            {
                const dil::TreePath p = somewhere(f);
                std::vector<Node>&  v = f.edit(p);
                const int at = rnd((int)v.size() + 1), k = 1 + rnd(3);
                for (int i = 0; i < k; ++i)
                    v.insert(v.begin() + at + i, random_node((int)p.size()));
                f.inserted(p, at, at + k - 1);
            }
            else if (op == 1)
            {
                const dil::TreePath p = somewhere(f);
                std::vector<Node>&  v = f.edit(p);
                if (v.empty())
                    continue;
                const int a = rnd((int)v.size()), b = a + rnd((int)v.size() - a);
                v.erase(v.begin() + a, v.begin() + b + 1);
                f.removed(p, a, b);
            }
            else if (op == 2)
            {
                // A block to another place: in the same parent, or under a node
                // that is not inside the parent it leaves.
                const dil::TreePath from = somewhere(f);
                std::vector<Node>&  v    = f.edit(from);
                if (v.empty())
                    continue;
                const int a = rnd((int)v.size()), b = a + rnd((int)v.size() - a), k = b - a + 1;
                const dil::TreePath to = rnd(2) ? from : somewhere(f);
                if (to.size() > from.size() && std::equal(from.begin(), from.end(), to.begin()))
                    continue;
                const int child = rnd(f.child_count(to) + 1);
                if (to == from && child >= a && child <= b + 1)
                    continue;
                std::vector<Node> block(v.begin() + a, v.begin() + b + 1);
                v.erase(v.begin() + a, v.begin() + b + 1);
                std::vector<Node>& d = f.edit(to);
                const int at = (to == from && child > b) ? child - k : child;
                d.insert(d.begin() + at, block.begin(), block.end());
                f.moved(from, a, b, to, child);
            }
            else if (op <= 5 && t.count())
                t.expand(rnd(t.count()));
            else if (op == 6 && t.count())
                t.collapse_recursively(rnd(t.count()));
            else if (op == 7)
                rnd(2) ? t.expand_recursively(-1) : t.collapse_recursively(-1);
            else if (op == 8)
                t.expand_to(somewhere(f));

            std::vector<dil::TreePath> want;
            shown(t, f, dil::TreePath(), want);
            bool ok = (int)want.size() == t.count();
            for (int i = 0; ok && i < t.count(); ++i)
                ok = t.path_of(i) == want[(size_t)i] && t.row_of(want[(size_t)i]) == i;
            if (!ok)
                ++bad;
        }
    }
    same(std::to_string(bad), "0", "random changes: bad steps of " + std::to_string(steps));
}

} // namespace

int main()
{
    flattening();
    following();
    list_tree();
    random_changes();
    printf("\n%d of %d checks passed\n", checks - failures, checks);
    return failures ? 1 : 0;
}
