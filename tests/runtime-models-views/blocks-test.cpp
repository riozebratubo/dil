// Drives v9 stage 2's test screen, tests\runtime-models-views\blocks-test.dil, frame by frame:
// blocks inside blocks, and if/else.
//
//   tests\runtime-models-views\screen-test.ps1 -Name blocks-test
//
// No window and no GL. Scale is 1, so a dp is a px. Frames are 10 ms apart.
#include "blocks-test.dil.h"

#include <math.h>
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

const float kDt   = 0.010f;
double      g_now = 0.0;

template <class C>
void frame(C& s)
{
    g_now += kDt;
    dil::set_frame_time(kDt, g_now);
    dil::Frame f = dil::begin_region(dil::Rect{ 0.0f, 0.0f, 800.0f, 3000.0f }, 1.0f);
    s.build(f.ctx);
    dil::end(f);
}

const std::vector<dil::Item*>& kids(dil::Item* it)
{
    static const std::vector<dil::Item*> none;
    const std::vector<dil::Item*>* k = it->child_list();
    return k ? *k : none;
}

// Everything under `it`, depth first, texts as they read and other items as
// '#', with a container's items in brackets.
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

template <class C>
dil::Item* child(C& s, size_t i)
{
    return kids(&s.root())[i];
}

template <class C>
void tap(C& s, dil::Item* it)
{
    const dil::Rect r = it->frame;
    dil::input::press(1, r.x + 1.0f, r.y + r.h * 0.5f, g_now);
    frame(s);
    dil::input::release(1, r.x + 1.0f, r.y + r.h * 0.5f, g_now);
    frame(s);
    frame(s);
}

template <class Row>
class Rows : public dil::Model<Row>
{
public:
    int count() const override { return (int)rows.size(); }
    const Row& row(int i) const override { return rows[(size_t)i]; }
    std::vector<Row> rows;
};

ui::Group group(const char* t, int n)
{
    ui::Group g;
    g.title = t;
    g.size  = n;
    return g;
}

ui::P person(const char* n)
{
    ui::P p;
    p.name = n;
    return p;
}

void nested()
{
    ui::BlocksTest s;
    frame(s);
    dil::Item* groups = child(s, 1);
    same(tree(groups), "[]", "no groups");

    Rows<ui::Group> gs;
    Rows<ui::P>     ps;
    gs.rows = { group("G", 1), group("H", 2) };
    ps.rows = { person("x") };
    s.set_groups(&gs);
    s.set_people(&ps);
    frame(s);
    same(tree(groups), "[[0:G [00a0 00b1] G/0/x] [1:H [10a0 10b1] [11a0 11b1] H/0/x]]",
         "groups, each with its rows of tags and its people");

    // The inner model changing reaches every copy of the outer block.
    ps.rows.push_back(person("y"));
    ps.inserted(1, 1);
    frame(s);
    same(tree(groups),
         "[[0:G [00a0 00b1] G/0/x G/1/y] [1:H [10a0 10b1] [11a0 11b1] H/0/x H/1/y]]",
         "a person added shows in every group");
    dil::Item* hy = kids(kids(groups)[1])[4];

    // An outer row changing reaches what the copies inside it read.
    gs.rows[1].title = "K";
    gs.changed(1, 1, ui::Group::F_title);
    frame(s);
    same(tree(groups),
         "[[0:G [00a0 00b1] G/0/x G/1/y] [1:K [10a0 10b1] [11a0 11b1] K/0/x K/1/y]]",
         "a group renamed renames what its copies show");
    check(kids(kids(groups)[1])[4] == hy, "a copy inside keeps its object when the outer row changes");

    // An outer row changing the count of an inner range.
    gs.rows[0].size = 3;
    gs.changed(0, 0, ui::Group::F_size);
    frame(s);
    same(tree(kids(groups)[0]), "[0:G [00a0 00b1] [01a0 01b1] [02a0 02b1] G/0/x G/1/y]",
         "a group grown grows its range of rows");

    // A list every copy reads.
    s.set_tags({ "p" });
    frame(s);
    same(tree(kids(groups)[0]), "[0:G [00p0] [01p0] [02p0] G/0/x G/1/y]", "the tags changed everywhere");

    // Handlers two and three blocks deep.
    tap(s, kids(kids(kids(groups)[1])[2])[0]);
    same(tree(child(s, 0)), "picked 110", "a tap two blocks deep wrote the component");
    tap(s, kids(kids(groups)[1])[4]);
    same(tree(child(s, 0)), "picked 1011", "a native handler in a Repeater inside a block");

    // Outer copies moved and removed, with copies inside.
    gs.rows = { gs.rows[1], gs.rows[0] };
    gs.moved(1, 1, 0);
    frame(s);
    same(tree(kids(groups)[0]), "[0:K [00p0] [01p0] K/0/x K/1/y]", "groups moved");
    check(kids(kids(groups)[0])[4] == hy, "the copy inside moved with its group");
    gs.rows.erase(gs.rows.begin());
    gs.removed(0, 0);
    frame(s);
    same(tree(groups), "[[0:G [00p0] [01p0] [02p0] G/0/x G/1/y]]", "a group removed with what is inside");
    s.set_groups(nullptr);
    frame(s);
    same(tree(groups), "[]", "no groups again");
}

void conditions()
{
    ui::BlocksTest s;
    frame(s);
    dil::Item* cond = child(s, 2);
    same(tree(cond), "[zero after]", "if");
    s.set_mode(1);
    frame(s);
    same(tree(cond), "[one after]", "else if");
    s.set_mode(3);
    frame(s);
    same(tree(cond), "[many 3 after []]", "else, and a second if after a plain child");
    check(kids(cond)[2]->frame.h == 6.0f, "the second if's copy is laid out");
    dil::Item* many = kids(cond)[0];
    s.set_mode(4);
    frame(s);
    same(tree(cond), "[many 4 after []]", "a copy kept while its branch holds");
    check(kids(cond)[0] == many, "the same copy");
    check(kids(cond)[2]->frame.h == 8.0f, "and its bindings follow");
    s.set_mode(0);
    frame(s);
    same(tree(cond), "[zero after]", "back to the first branch");

    dil::Item* flags = child(s, 3);
    same(tree(flags), "[[0 on] [1 off] [2 on]]", "an if inside a for, over each row");
    s.set_flags({ false, true });
    frame(s);
    same(tree(flags), "[[0 off] [1 on]]", "the rows changed");
}

void loaders()
{
    ui::BlocksTest s;
    frame(s);
    frame(s);
    dil::Item* col = child(s, 4);
    same(tree(col), "[[small] [[]] ready 1]", "a Loader shows its Component; a sized one too");
    dil::Item* sized = kids(kids(col)[1])[0];
    check(sized->frame.w == 120.0f && sized->frame.h == 30.0f, "a sized Loader's element takes its size");
    check(kids(col)[0]->frame.w == kids(kids(col)[0])[0]->frame.w, "an unsized Loader is its element's size");

    s.set_wide(true);
    frame(s);
    frame(s);
    same(tree(col), "[[[big 0]] [[]] ready 2]", "the other Component, loaded");
    tap(s, kids(kids(col)[0])[0]);
    same(tree(col), "[[[big 1]] [[]] ready 2]", "its own state, changed by its own tap");
    check(kids(col)[0]->frame.w == 50.0f, "the Loader follows its new element's size");

    s.set_shown(false);
    frame(s);
    frame(s);
    same(tree(col), "[[] [[]] empty 2]", "inactive: nothing loaded, status Null");
    s.set_shown(true);
    frame(s);
    frame(s);
    same(tree(col), "[[[big 0]] [[]] ready 3]", "active again: a new element, loaded again");

    Rows<ui::P> ps;
    ps.rows = { person("x"), person("y") };
    s.set_people(&ps);
    frame(s);
    dil::Item* cards = child(s, 5);
    same(tree(cards), "[[0:x:false] [1:y:false]]", "a Component delegate with required properties");
    same(tree(child(s, 8)), "cards 40", "the cards column is two rows of 20");
    tap(s, kids(cards)[1]);
    same(tree(cards), "[[0:x:false] [1:y:true]]", "its own property, set by its own handler");
    check(kids(cards)[1]->frame.h == 40.0f, "and read by its own bindings");
    same(tree(child(s, 8)), "cards 60", "and heard by what reads the column around it");
    ps.rows.insert(ps.rows.begin(), person("w"));
    ps.inserted(0, 0);
    frame(s);
    same(tree(cards), "[[0:w:false] [1:x:false] [2:y:true]]", "a copy keeps its own state as rows move under it");
    ps.rows[2].name = "z";
    ps.changed(2, 2, ui::P::F_name);
    frame(s);
    same(tree(cards), "[[0:w:false] [1:x:false] [2:z:true]]", "a required property follows its role");
}

void instantiated()
{
    ui::BlocksTest s;
    frame(s);
    dil::Item* counts = child(s, 6);
    same(tree(counts), "0 0 6 0", "nothing made while inactive; the Repeater announced its three");
    s.set_armed(true);
    for (int i = 0; i < 10; ++i)
        frame(s);
    same(tree(counts), "3 2 6 0", "two timers made and announced; at 50 and 70 ms they rang 3 times in 100 ms");
    for (int i = 0; i < 20; ++i)
        frame(s);
    same(tree(counts), "10 2 6 0", "they keep ringing, 10 times in 300 ms: ticked though nobody holds them");
    s.set_alarms(1);
    frame(s);
    frame(s);
    same(tree(counts).substr(tree(counts).find(' ')), " 1 6 0", "one removed and announced");
    s.set_armed(false);
    frame(s);
    frame(s);
    const std::string quiet = tree(counts);
    for (int i = 0; i < 20; ++i)
        frame(s);
    same(tree(counts), quiet, "inactive: none left to ring");
    same(quiet.substr(quiet.find(' ')), " 0 6 0", "the last one removed");

    s.set_dots(5);
    frame(s);
    frame(s);
    same(tree(counts).substr(tree(counts).find(' ')), " 0 15 0", "items 3 and 4 added");
    s.set_dots(1);
    frame(s);
    frame(s);
    same(tree(counts).substr(tree(counts).find(' ')), " 0 15 4", "four removed");
}

} // namespace

int main()
{
    nested();
    conditions();
    loaders();
    instantiated();
    printf("\n%d of %d checks passed\n", checks - failures, checks);
    return failures ? 1 : 0;
}
