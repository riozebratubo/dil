// sortfilter-runtime-test.cpp ported onto dil/test. Same
// dil::SortFilter/dil::GroupModel checks over a VecModel, with a listener
// writing down every notice, just DIL_TESTs instead of a hand-rolled
// check()/main().
//
//   .\tests\runtime-models-views\sortfilter-runtime-dtest.ps1
#include "dil/runtime/dil.h"
#include "dil/runtime/dil_model.h"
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

struct Person
{
    std::string name;
    int         age = 0;
};

// Keys: 0 name, 1 age.
int compare(const Person& a, const Person& b, int key, int (*)(const std::string&, const std::string&))
{
    if (key == 0)
        return a.name < b.name ? -1 : (b.name < a.name ? 1 : 0);
    return a.age < b.age ? -1 : (b.age < a.age ? 1 : 0);
}

int g_min_age = 0;
bool adults(void*, const Person& p) { return p.age >= g_min_age; }

// Every notice, as text, and the rows as the listener last read them.
class Log : public dil::ModelListener
{
public:
    explicit Log(dil::Model<Person>& m) : m_(m) { m_.listen(this); }
    ~Log() { m_.unlisten(this); }

    void model_inserted(int f, int l) override { note("+" + std::to_string(f) + "-" + std::to_string(l)); }
    void model_removed(int f, int l) override { note("-" + std::to_string(f) + "-" + std::to_string(l)); }
    void model_moved(int f, int l, int t) override
    {
        note("m" + std::to_string(f) + "-" + std::to_string(l) + ">" + std::to_string(t));
    }
    void model_changed(int f, int l, uint64_t) override { note("c" + std::to_string(f) + "-" + std::to_string(l)); }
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
    dil::Model<Person>& m_;
};

std::string rows(const dil::Model<Person>& m)
{
    std::string s;
    for (int i = 0; i < m.count(); ++i)
        s += (i ? " " : "") + m.row(i).name + std::to_string(m.row(i).age);
    return s;
}

Person p(const char* n, int a)
{
    Person x;
    x.name = n;
    x.age  = a;
    return x;
}

} // namespace

DIL_TEST(SortFilterRuntime, sorting)
{
    dil::VecModel<Person> src({ p("dan", 40), p("amy", 25), p("cat", 17), p("bob", 33) });
    dil::SortFilter<Person> sf;
    sf.set_compare(&compare);
    Log log(sf);
    sf.set_source(&src);
    same(rows(sf), "dan40 amy25 cat17 bob33", "unsorted: the source's order");
    same(log.take(), "r", "a new source starts the rows");

    sf.set_sort(0, true);
    same(rows(sf), "amy25 bob33 cat17 dan40", "by name");
    sf.set_sort(1, false);
    same(rows(sf), "dan40 bob33 amy25 cat17", "by age, descending");
    log.take();

    // A row inserted in the source goes where it sorts.
    src.insert(0, p("eve", 30));
    same(rows(sf), "dan40 bob33 eve30 amy25 cat17", "an insert lands in order");
    same(log.take(), "+2-2", "one insert, where it landed");
    same(std::to_string(sf.map_to_source(2)), "0", "and maps to the source's row 0");
    same(std::to_string(sf.map_from_source(1)), "0", "the source's dan is first");

    // A row removed from the source.
    src.remove(2);   // amy
    same(rows(sf), "dan40 bob33 eve30 cat17", "a removal");
    same(log.take(), "-3-3", "one removal, where it was");

    // A key that changed moves its row, and says so.
    Person* c = src.edit(2);   // cat
    c->age = 50;
    src.changed(2, 2, 2);
    same(rows(sf), "cat50 dan40 bob33 eve30", "cat is oldest now");
    same(log.take(), "m3-3>0 c0-0", "moved to the top, then changed");

    // A change that keeps the order is only a change.
    src.edit(2)->name = "kat";
    src.changed(2, 2, 1);
    same(log.take(), "c0-0", "a change in place");

    // A move in the source does not reorder a sorted view.
    src.move(0, 3);
    same(rows(sf), "kat50 dan40 bob33 eve30", "a source move leaves the sorted order");
    same(log.take(), "", "and says nothing");

    // Back to the source's order.
    sf.set_sort(-1, true);
    same(rows(sf), "dan40 kat50 bob33 eve30", "unsorted again, following the move");
}

// Review 2026-12-11 A1-A3: many rows at once.
DIL_TEST(SortFilterRuntime, many_rows_at_once)
{
    dil::VecModel<Person> src;
    dil::SortFilter<Person> sf;
    sf.set_compare(&compare);
    sf.set_source(&src);
    sf.set_sort(1, true);
    Log log(sf);

    auto sorted = [&] {
        for (int i = 1; i < sf.count(); ++i)
            if (sf.row(i - 1).age > sf.row(i).age)
                return false;
        return true;
    };

    // A bulk insert is merged in: in order, every row there.
    std::vector<Person> many;
    for (int i = 0; i < 300; ++i)
        many.push_back(p("x", (i * 7919) % 1000));
    src.insert_many(0, many);
    check(sf.count() == 300 && sorted(), "300 rows inserted at once are all there, in order");
    check(log.take().find('r') == std::string::npos, "and said as inserts, not a reset");

    // More at once than a listener keeps apart: one reset.
    std::vector<Person> lots;
    for (int i = 0; i < 6000; ++i)
        lots.push_back(p("y", (i * 104729) % 5000));
    src.insert_many(150, lots);
    check(sf.count() == 6300 && sorted(), "6000 more are all there, in order");
    same(log.take(), "r", "said as one reset");

    // Every key changed: the new order, as one reset (it was a move a row).
    for (int i = 0; i < src.count(); ++i)
        src.edit(i)->age = 100000 - src.row(i).age;
    src.changed(0, src.count() - 1, 2);
    check(sf.count() == 6300 && sorted(), "every key changed: in order again");
    same(log.take(), "r", "said as one reset");

    // Rows side by side leave as one notice.
    src.clear();
    same(log.take(), "-0-6299", "a model cleared is one removal");

    // A few rows whose keys changed still move one by one, and changes of
    // rows side by side are one notice.
    src.insert_many(0, { p("a", 1), p("b", 2), p("c", 3), p("d", 4) });
    log.take();
    src.edit(0)->age = 9;
    src.edit(1)->age = 8;
    src.changed(0, 1, 2);
    same(rows(sf), "c3 d4 b8 a9", "two keys changed: where they sort");
    check(log.take().find("c2-3") != std::string::npos, "and their change is one notice for both");
}

DIL_TEST(SortFilterRuntime, filtering)
{
    dil::VecModel<Person> src({ p("dan", 40), p("amy", 15), p("cat", 17), p("bob", 33) });
    dil::SortFilter<Person> sf;
    sf.set_compare(&compare);
    sf.set_source(&src);
    sf.set_sort(0, true);
    Log log(sf);
    g_min_age = 18;
    sf.set_filter(&adults, nullptr);
    same(rows(sf), "bob33 dan40", "only adults");
    same(log.take(), "-0-0 -1-1", "the others went one by one");

    // What the filter reads changes: rows come back where they sort.
    g_min_age = 16;
    sf.refilter();
    same(rows(sf), "bob33 cat17 dan40", "the bar lowered");
    same(log.take(), "+1-1", "cat came back in place");

    // A row that no longer passes goes; one that now does comes.
    src.edit(0)->age = 12;   // dan
    src.changed(0, 0, 2);
    src.edit(1)->age = 21;   // amy
    src.changed(1, 1, 2);
    same(rows(sf), "amy21 bob33 cat17", "dan out, amy in");
    same(log.take(), "-2-2 +0-0", "a removal and an insert");

    // An insert the filter refuses says nothing.
    src.append(p("zed", 3));
    same(log.take(), "", "a refused insert");
    same(std::to_string(sf.count()), "3", "still three");

    // The source going away empties it.
    {
        dil::SortFilter<Person> inner;
        {
            dil::VecModel<Person> gone({ p("x", 1) });
            inner.set_source(&gone);
            same(std::to_string(inner.count()), "1", "one row");
        }
        same(std::to_string(inner.count()), "0", "the source destroyed: none");
    }
}

// Two SortFilters, one over the other.
DIL_TEST(SortFilterRuntime, chained)
{
    dil::VecModel<Person> src({ p("dan", 40), p("amy", 15), p("cat", 17), p("bob", 33) });
    dil::SortFilter<Person> a, b;
    a.set_compare(&compare);
    b.set_compare(&compare);
    g_min_age = 18;
    a.set_source(&src);
    a.set_filter(&adults, nullptr);
    b.set_source(&a);
    b.set_sort(1, true);
    same(rows(b), "bob33 dan40", "filtered, then sorted by age");
    src.append(p("eve", 20));
    same(rows(b), "eve20 bob33 dan40", "an insert passes through both");
}

// A DelegateModel's groups.
DIL_TEST(SortFilterRuntime, groups)
{
    dil::VecModel<Person> src({ p("dan", 40), p("amy", 15), p("cat", 17), p("bob", 33) });
    dil::GroupModel<Person> g;
    g.set_defaults(1u << 2);   // group 2 includes rows by default; group 1 does not
    g.set_source(&src);
    Log log(g);
    same(rows(g), "dan40 amy15 cat17 bob33", "filtered on items: every row");
    same(std::to_string(g.group_count(1)), "0", "nobody selected");
    same(std::to_string(g.group_count(2)), "4", "everybody in the default group");

    g.set_filter_group(1);
    same(rows(g), "", "filtered on the empty group");
    log.take();
    const uint32_t rev = g.groups_revision();
    g.set_in(2, 1, true);   // cat
    g.set_in(0, 1, true);   // dan
    same(rows(g), "dan40 cat17", "rows in the group, in the source's order");
    same(log.take(), "+0-0 +0-0", "each joined where it belongs");
    check(g.groups_revision() != rev, "the counts' revision moved");
    same(std::to_string(g.index_in(2, 1)), "1", "cat is the group's second");
    same(std::to_string(g.map_to_source(1)), "2", "which is the source's 2");

    // A source insert: new rows join the default groups, not this one.
    src.insert(1, p("eve", 20));
    same(rows(g), "dan40 cat17", "an insert outside the group");
    same(std::to_string(g.map_to_source(1)), "3", "cat moved down in the source");
    same(std::to_string(g.group_count(2)), "5", "eve joined the default group");

    // Leaving the group; a row removed from the source.
    g.set_in(3, 1, false);
    same(rows(g), "dan40", "cat left");
    src.remove(0);
    same(rows(g), "", "dan removed from the source");
    same(log.take(), "-1-1 -0-0", "removals where they were");

    g.remove_from(2, 0, 2);
    same(std::to_string(g.group_count(2)), "2", "two rows taken out of group 2");
}

// addGroups, removeGroups and setGroups, by position in a group; several rows
// removed from the source at once.
DIL_TEST(SortFilterRuntime, group_changes)
{
    dil::VecModel<Person> src({ p("a", 1), p("b", 2), p("c", 3), p("d", 4), p("e", 5) });
    dil::GroupModel<Person> g;
    g.set_defaults(1u << 1);
    g.set_source(&src);
    g.set_filter_group(2);
    Log log(g);
    g.change_groups(1, 1, 2, 1u << 2, dil::GroupsHow::Add);   // b and c join 2
    same(rows(g), "b2 c3", "added by their place in group 1");
    same(log.take(), "+0-0 +1-1", "one insert each");
    same(g.group_row(2, 1).name, "c", "group 2's second row");
    same(g.group_row(1, 4).name + std::to_string(g.group_row(1, 4).age), "e5", "group 1's last");
    same(g.group_row(2, 7).name, "", "past the end: a default row");
    same(std::to_string(g.source_in(2, 0)), "1", "b is the source's 1");

    g.change_groups(0, 0, 5, 1u << 2, dil::GroupsHow::Set);   // everyone: group 2 only
    same(std::to_string(g.group_count(1)), "0", "set: out of group 1");
    same(rows(g), "a1 b2 c3 d4 e5", "set: all in group 2");
    log.take();

    g.change_groups(2, 3, 9, 1u << 2, dil::GroupsHow::Remove);   // d, e; the count runs past the end
    same(rows(g), "a1 b2 c3", "removed from the fourth on");
    same(log.take(), "-3-3 -3-3", "each where it was");
    g.change_groups(2, 0, 1, 1u << 0, dil::GroupsHow::Remove);
    same(std::to_string(g.group_count(0)), "5", "nobody leaves items");

    // Rows 0..2 of the source go at once: a and c shown, b too.
    src.remove(0, 2);   // a, b
    same(rows(g), "c3", "two shown rows removed together");
    same(log.take(), "-1-1 -0-0", "last first, each where it was");
    same(std::to_string(g.map_to_source(0)), "0", "c is the source's first now");
    same(std::to_string(g.group_count(0)), "3", "items shrank");
}

// Review 2026-11-05c: a listener may stop or start others listening from its
// notice -- dyn's repeat over a list builds a row whose own repeat listens to
// the same list, and lets go of last time's rows, which stop listening. The
// model walked its listener vector in place: one that went shifted the rest
// down, so the next was told twice (past the shrunken end) and a stale slot
// could be called; one that came could move the vector out from under it.
namespace {

struct Count final : dil::ModelListener
{
    int  heard = 0;
    void model_inserted(int, int) override { ++heard; }
    void model_removed(int, int) override {}
    void model_moved(int, int, int) override {}
    void model_changed(int, int, uint64_t) override {}
    void model_reset() override {}
    void model_gone(dil::ModelBase*) override {}
};

struct Churn final : dil::ModelListener
{
    dil::ModelBase*            m = nullptr;
    dil::ModelListener*        drop = nullptr;
    std::vector<dil::ModelListener*> add;
    int  heard = 0;
    void model_inserted(int, int) override
    {
        ++heard;
        if (drop)
            m->unlisten(drop);
        for (dil::ModelListener* l : add)
            m->listen(l);
    }
    void model_removed(int, int) override {}
    void model_moved(int, int, int) override {}
    void model_changed(int, int, uint64_t) override {}
    void model_reset() override {}
    void model_gone(dil::ModelBase*) override {}
};

} // namespace

DIL_TEST(SortFilterRuntime, listeners_may_come_and_go_from_a_notice)
{
    Churn              a;
    Count              b, c;
    std::vector<Count> more(40);
    dil::VecModel<int> m;   // after its listeners: it goes first, and tells them so
    a.m    = &m;
    a.drop = &b;
    m.listen(&a);
    m.listen(&b);
    m.listen(&c);
    m.append(1);
    same(std::to_string(a.heard), "1", "the one that churns hears it");
    same(std::to_string(b.heard), "0", "the one it dropped first does not");
    same(std::to_string(c.heard), "1", "the one after it hears it once");

    // Many come at once: the vector grows, and they are told from the next notice on.
    a.drop = nullptr;
    for (Count& x : more)
        a.add.push_back(&x);
    m.append(2);
    same(std::to_string(c.heard), "2", "the one already there hears it");
    same(std::to_string(more[0].heard), "0", "one that came during it does not");
    a.add.clear();
    m.append(3);
    same(std::to_string(more[39].heard), "1", "and hears the next");
    same(std::to_string(c.heard), "3", "once each");
}
