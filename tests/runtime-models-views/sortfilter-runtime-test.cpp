// v9 stage 5: dil::SortFilter against a VecModel, with a listener writing down
// every notice, so the order it keeps and what it says are checked on their own.
//
//   tests\runtime-models-views\runtime-test.ps1 -Name sortfilter-runtime-test
#include "dil/runtime/dil.h"
#include "dil/runtime/dil_model.h"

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

void sorting()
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

void filtering()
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

// refilter() takes rows that come or go side by side in one notice, and a
// listener that reads the rows during each notice sees them as they are then.
class Mirror : public dil::ModelListener
{
public:
    explicit Mirror(dil::Model<Person>& m) : m_(m)
    {
        m_.listen(this);
        model_reset();
    }
    ~Mirror() { m_.unlisten(this); }

    void model_inserted(int f, int l) override
    {
        for (int i = f; i <= l; ++i)
            rows.insert(rows.begin() + i, m_.row(i).name);
    }
    void model_removed(int f, int l) override { rows.erase(rows.begin() + f, rows.begin() + l + 1); }
    void model_moved(int, int, int) override { rows.push_back("moved?"); }
    void model_changed(int f, int l, uint64_t) override
    {
        for (int i = f; i <= l; ++i)
            rows[(size_t)i] = m_.row(i).name;
    }
    void model_reset() override
    {
        rows.clear();
        for (int i = 0; i < m_.count(); ++i)
            rows.push_back(m_.row(i).name);
    }
    void model_gone(dil::ModelBase*) override {}

    std::vector<std::string> rows;

private:
    dil::Model<Person>& m_;
};

void refilter_runs()
{
    dil::VecModel<Person> src({ p("a", 10), p("b", 20), p("c", 30), p("d", 40), p("e", 50), p("f", 60) });
    dil::SortFilter<Person> sf;
    sf.set_compare(&compare);
    sf.set_source(&src);
    sf.set_sort(1, true);
    g_min_age = 0;
    sf.set_filter(&adults, nullptr);
    Log log(sf);
    g_min_age = 40;
    sf.refilter();
    same(rows(sf), "d40 e50 f60", "three side by side went");
    same(log.take(), "-0-2", "in one notice");
    g_min_age = 0;
    sf.refilter();
    same(log.take(), "+0-2", "and came back in one");

    // Randomised: the rows a stable sort of the kept ones gives, and a
    // listener that kept up.
    unsigned seed = 99;
    auto     rnd  = [&](int n) {
        seed = seed * 1103515245u + 12345u;
        return (int)((seed >> 8) % (unsigned)n);
    };
    int bad = 0, steps = 0;
    for (int round = 0; round < 200; ++round)
    {
        std::vector<Person> v;
        const int n = rnd(40);
        for (int i = 0; i < n; ++i)
            v.push_back(p(std::to_string(i).c_str(), rnd(30)));
        dil::VecModel<Person> m(v);
        dil::SortFilter<Person> f;
        f.set_compare(&compare);
        f.set_source(&m);
        const bool by_age = rnd(3) != 0, asc = rnd(2) == 0;
        if (by_age)
            f.set_sort(1, asc);
        g_min_age = 0;
        f.set_filter(&adults, nullptr);
        Mirror mir(f);
        for (int step = 0; step < 10; ++step, ++steps)
        {
            g_min_age = rnd(31);
            f.refilter();
            std::vector<int> want;
            for (int i = 0; i < n; ++i)
                if (v[(size_t)i].age >= g_min_age)
                    want.push_back(i);
            if (by_age)
                std::stable_sort(want.begin(), want.end(), [&](int a, int b) {
                    return asc ? v[(size_t)a].age < v[(size_t)b].age : v[(size_t)a].age > v[(size_t)b].age;
                });
            std::vector<std::string> names;
            for (int s : want)
                names.push_back(v[(size_t)s].name);
            if (mir.rows != names || f.count() != (int)want.size())
                ++bad;
        }
    }
    same(std::to_string(bad), "0", "randomised refilter: bad steps of " + std::to_string(steps));
}

// Two SortFilters, one over the other.
void chained()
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
void groups()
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
void group_changes()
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

} // namespace

int main()
{
    sorting();
    filtering();
    refilter_runs();
    chained();
    groups();
    group_changes();
    printf("\n%d of %d checks passed\n", checks - failures, checks);
    return failures ? 1 : 0;
}
