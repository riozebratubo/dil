// tree-runtime-test.cpp ported onto dil/test. Same
// dil::TreeRows checks over a hand-written TreeModel and a ListTree of
// recursive structs, with a listener writing down every notice, just
// DIL_TESTs instead of a hand-rolled check()/main().
//
//   .\tests\runtime-models-views\tree-runtime-dtest.ps1
#include "dil/runtime/dil.h"
#include "dil/runtime/dil_tree.h"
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

} // namespace

DIL_TEST(TreeRuntime, flattening)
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

DIL_TEST(TreeRuntime, following)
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

// Review 2026-11-21d: expandKey's record of what is open is kept beside each
// open path and moved along with it, rather than every key asked again on
// every change. A rename re-keys the node (it kept the old key: an open
// folder renamed came back closed after a reset), a removal does not leave
// the removed node's keys on the sibling that slides onto its path, and a
// moved node is keyed under its new parent.
DIL_TEST(TreeRuntime, expand_keys_follow_changes)
{
    Files f;
    f.top = { n("docs", { n("x", { n("x1") }), n("y", { n("y1") }), n("old", { n("c.txt") }) }), n("music"),
              n("src", { n("main.cpp") }) };
    dil::TreeRows<Node> t;
    int asked = 0;
    t.key_of = [&](const dil::TreePath& p) {
        ++asked;
        return f.node(p).name;
    };
    t.set_source(&f);
    t.expand(0);   // docs
    t.expand(3);   // old
    t.expand(2);   // y
    same(rows(t), "docs/0+* x/1* y/1+* y1/2 old/1+* c.txt/2 music/0 src/0*", "docs, y and old open");

    // Inserting asks no key of the nodes that stay open.
    asked = 0;
    f.top.insert(f.top.begin() + 1, n("bin"));
    f.inserted({}, 1, 1);
    same(std::to_string(asked), "0", "an insert asks no keys");

    // old renamed, then the tree replaced in another order: older stays open.
    f.edit({ 0 })[2].name = "older";
    f.changed({ 0, 2 }, 1);
    std::swap(f.edit({ 0 })[0], f.edit({ 0 })[2]);   // older, y, x
    f.reset();
    same(rows(t), "docs/0+* older/1+* c.txt/2 y/1+* y1/2 x/1* bin/0 music/0 src/0*", "renamed and reordered: still open");

    // older removed: y slides onto its path, and keeps its own keys.
    f.edit({ 0 }).erase(f.edit({ 0 }).begin());
    f.removed({ 0 }, 0, 0);
    same(rows(t), "docs/0+* y/1+* y1/2 x/1* bin/0 music/0 src/0*", "older gone");
    f.edit({ 0 })[1].children.push_back(n("x2"));   // nothing that opens
    std::swap(f.edit({ 0 })[0], f.edit({ 0 })[1]);  // x, y
    f.reset();
    same(rows(t), "docs/0+* x/1* y/1+* y1/2 bin/0 music/0 src/0*", "y open, x closed, after a reset");

    // y moved to the top level, after src: open under its new parent's keys.
    Node y = f.edit({ 0 })[1];
    f.edit({ 0 }).erase(f.edit({ 0 }).begin() + 1);
    f.top.push_back(y);
    f.moved({ 0 }, 1, 1, {}, 4);
    same(rows(t), "docs/0+* x/1* bin/0 music/0 src/0* y/0+* y1/1", "moved, open");
    std::rotate(f.top.begin(), f.top.end() - 1, f.top.end());   // y first
    f.reset();
    same(rows(t), "y/0+* y1/1 docs/0+* x/1* bin/0 music/0 src/0*", "a reset finds y at the top");
}

DIL_TEST(TreeRuntime, list_tree)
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

// Review 2026-11-01b: expanding recursively spliced the rows below once for
// every node it opened and said so node by node -- quadratic in a large tree.
// Now the opening comes first and each run of new rows is one splice and one
// notice; every notice still matches the rows as they are when it is sent.
namespace {

std::vector<Node> wide(int fan, int depth, const std::string& prefix = "n")
{
    std::vector<Node> v;
    for (int i = 0; i < fan; ++i)
    {
        Node x;
        x.name = prefix + std::to_string(i);
        if (depth > 1)
            x.children = wide(fan, depth - 1, x.name + ".");
        v.push_back(std::move(x));
    }
    return v;
}

// Every notice checked against the rows as they stand when it comes: an
// insert's rows are under the row before them, and the count is what the
// notices so far add up to.
class Checker : public dil::ModelListener
{
public:
    Checker(dil::TreeRows<Node>& t) : t_(t), count_(t.count()) { t_.listen(this); }
    ~Checker() { t_.unlisten(this); }

    void model_inserted(int f, int l) override
    {
        ++inserts;
        count_ += l - f + 1;
        ok = ok && t_.count() == count_ && f >= 1 && t_.depth(f) <= t_.depth(f - 1) + 1;
        for (int i = f; ok && i <= l; ++i)
            ok = t_.depth(i) >= 1;   // a top-level row never comes from opening one
    }
    void model_removed(int, int) override { ok = false; }
    void model_moved(int, int, int) override { ok = false; }
    void model_changed(int f, int l, uint64_t) override
    {
        ++changes;
        for (int i = f; ok && i <= l; ++i)
            ok = i < t_.count() && t_.is_expanded(i);
    }
    void model_reset() override
    {
        ++resets;
        count_ = t_.count();
    }
    void model_gone(dil::ModelBase*) override {}

    bool ok      = true;
    int  inserts = 0, changes = 0, resets = 0;

private:
    dil::TreeRows<Node>& t_;
    int                  count_;
};

} // namespace

DIL_TEST(TreeRuntime, expanding_a_large_tree_is_one_splice)
{
    std::vector<Node>   top = wide(30, 3);   // 30 + 900 + 27000 nodes
    dil::ListTree<Node> src;
    src.children = [](const Node& r) -> const std::vector<Node>& { return r.children; };
    src.set(&top);
    dil::TreeRows<Node> t;
    t.set_source(&src);
    {
        Checker c(t);
        t.expand_recursively(-1);
        same(std::to_string(t.count()), "27930", "every node shows");
        check(c.ok, "every notice matched the rows");
        // From all closed, each top-level node's rows are one run after it.
        same(std::to_string(c.inserts), "30", "one insert per top-level node");
        same(std::to_string(c.resets), "0", "no reset");
    }
    same(t.row(1).name, "n0.0", "depth first");
    same(t.row(2).name, "n0.0.0", "its child");
    same(t.row(31).name, "n0.0.29", "its last child");
    same(t.row(32).name, "n0.1", "the next");

    // One node, from closed: one run.
    t.collapse_recursively(-1);
    {
        Checker c(t);
        t.expand_recursively(5);
        same(std::to_string(t.count()), std::to_string(30 + 30 + 900), "n5 and everything under it");
        check(c.ok, "every notice matched the rows");
        same(std::to_string(c.inserts), "1", "one insert");
        // n5's row before; its 30 children each after, apart (rows of theirs between).
        same(std::to_string(c.changes), "31", "n5's row, then each child's");
    }

    // Partly open already: a run under each open row, every notice true when sent.
    t.collapse_recursively(-1);
    t.expand(0);
    t.expand(2);   // n0.1, inside it
    {
        Checker c(t);
        t.expand_recursively(-1);
        same(std::to_string(t.count()), "27930", "every node shows");
        check(c.ok, "every notice matched the rows");
        check(c.resets == 0 && c.inserts > 1, "runs, not a reset: " + std::to_string(c.inserts) + " inserts");
    }
    same(t.row(2).name, "n0.0.0", "n0.0 opened, its children right below it");
    same(t.row(32).name, "n0.1", "n0.1 after them");
    same(t.row(33).name, "n0.1.0", "with its children, which showed already");
    same(t.row(63).name, "n0.2", "then n0.2");
    same(t.row(64).name, "n0.2.0", "now open too");

    // Many runs (a tree opened a level, then all of it): one splice and a reset.
    t.collapse_recursively(-1);
    t.expand_recursively(-1, 1);   // the 30 top-level nodes open: 900 closed rows show
    {
        Checker c(t);
        t.expand_recursively(-1);
        same(std::to_string(t.count()), "27930", "every node shows");
        same(std::to_string(c.resets), "1", "900 runs: a reset");
        same(std::to_string(c.inserts), "0", "and no inserts");
    }
}
