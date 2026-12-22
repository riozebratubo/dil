// Drives v9 stage 4's test screen, tests\runtime-models-views\views-test.dil, frame by frame:
// ListViews over a C++ model, an int, a list and a ListModel, in the form and
// with a block written inside the view.
//
//   tests\runtime-models-views\screen-test.ps1 -Name views-test
//
// No window and no GL. Scale is 1, so a dp is a px. Frames are 10 ms apart.
#include "views-test.dil.h"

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
    dil::Frame f = dil::begin_region(dil::Rect{ 0.0f, 0.0f, 400.0f, 1200.0f }, 1.0f);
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

template <class C>
dil::Item* child(C& s, size_t i)
{
    return kids(&s.root())[i];
}

template <class C>
void tap(C& s, dil::Item* it, float dx = 1.0f)
{
    const dil::Rect r = it->frame;
    dil::input::press(1, r.x + dx, r.y + r.h * 0.5f, g_now);
    frame(s);
    dil::input::release(1, r.x + dx, r.y + r.h * 0.5f, g_now);
    frame(s);
    frame(s);
}

class People : public dil::Model<ui::Person>
{
public:
    int count() const override { return (int)rows.size(); }
    const ui::Person& row(int i) const override { return rows[(size_t)i]; }
    std::vector<ui::Person> rows;
};

ui::Person person(int i)
{
    ui::Person p;
    p.name = "p" + std::to_string(i);
    p.age  = i;
    p.team = std::string(1, (char)('a' + (i / 4) % 26)) + "team";
    return p;
}

dil::ListView* view(ui::ViewsTest& s, size_t i)
{
    return static_cast<dil::ListView*>(child(s, i));
}

// The first and last rows with copies, as "first..last".
std::string window(const dil::ListView& v)
{
    int first = -1, last = -1;
    for (int r = 0; r < v.rows; ++r)
        if (v.copy_at(r))
        {
            if (first < 0)
                first = r;
            last = r;
        }
    return first < 0 ? std::string("none") : std::to_string(first) + ".." + std::to_string(last);
}

void model_view()
{
    ui::ViewsTest s;
    People        people;
    for (int i = 0; i < 10000; ++i)
        people.rows.push_back(person(i));
    s.set_people(&people);
    frame(s);
    frame(s);

    dil::ListView* v = view(s, 1);
    same(std::to_string(v->rows), "10000", "ten thousand rows");
    // A 10 px header: rows 0 to 9 start before 300.
    same(window(*v), "0..9", "only ten copies for a 300 px view of 30 px rows");
    same(tree(v->item_at_index(3)), "[3:p3:3]", "a copy reads its row");
    same(tree(v->item_at_index(2)), "[2:p2:2*]", "the current row knows it is current");
    same(std::to_string((int)v->content_size().h), "300015", "content: header, rows and footer");
    same(std::to_string((int)(v->item_at_index(0)->frame.y - v->frame.y)), "10", "rows after the header");
    same(std::to_string((int)v->item_at_index(0)->frame.w), "390", "ListView.view.width - 10");
    same(tree(kids(v)[0]), "[]", "the highlight first, under the rows");
    same(std::to_string((int)(kids(v)[0]->frame.y - v->frame.y)), "70", "the highlight on row 2");
    same(tree(child(s, 5)), "10000 1000 10 2 at 0", "counts through bindings");

    // Scrolled: new rows get copies, old ones go.
    v->set_content_y(150000.0f);
    frame(s);
    frame(s);
    // Rows start at 10 + 30 r: 4999 and 5009 each show in part.
    same(window(*v), "4999..5009", "the window moved, the header before the rows: " + window(*v));
    same(tree(v->item_at_index(5000)), "[5000:p5000:5000]", "row 5000's copy reads row 5000");
    check((int)v->item_at_index(5000)->frame.y == (int)v->frame.y + 10, "and is 10 px down");

    // A row changed in C++ redraws its copy.
    people.rows[5001].name = "changed";
    people.changed(5001, 5001, ui::Person::F_name);
    frame(s);
    same(tree(v->item_at_index(5001)), "[5001:changed:5001]", "a changed row redraws");

    // Rows inserted above the window: copies keep their rows' content.
    people.rows.insert(people.rows.begin(), person(-1));
    people.inserted(0, 0);
    frame(s);
    frame(s);
    same(tree(child(s, 5)).substr(0, 5), "10001", "the count follows an insert");
    same(tree(v->item_at_index(5002)), "[5002:changed:5001]", "the changed row is one further down");

    // A tap on a copy reaches its handler.
    tap(s, v->item_at_index(5003), 50.0f);
    same(tree(child(s, 0)), "tapped p5002", "a tap in a copy runs its handler with its row");

    // The component's inspector sees the block's live copies only.
    same(std::to_string(v->live_count()), "11", "eleven live copies");

    // The current row: it followed the insert, and moves the view back to it.
    same(std::to_string(v->current_index()), "3", "the current row followed the insert");
    tap(s, kids(child(s, 6))[4]);
    for (int i = 0; i < 200; ++i)
        frame(s);
    same(std::to_string(v->current_index()), "4", "incrementCurrentIndex");
    same(window(*v), "4..13", "the view went back to it, row 4 at the top: " + window(*v));
    same(tree(v->item_at_index(4)), "[4:p3:3*]", "row 4 is current now");
    tap(s, kids(child(s, 6))[5]);
    same(tree(child(s, 0)), "current 4 valid true", "currentIndex and currentItem from a handler");
    s.set_people(nullptr);
    frame(s);
    frame(s);
    same(window(*v), "none", "no model, no copies");
}

void sectioned()
{
    ui::ViewsTest s;
    People        people;
    for (int i = 0; i < 400; ++i)
        people.rows.push_back(person(i));
    s.set_people(&people);
    frame(s);
    frame(s);
    dil::ListView* v = view(s, 8);
    same(v->section_of(5), "b", "the first letter of row 5's team");
    same(tree(v->item_at_index(0)), "p0 a1", "a delegate reads its section, and that it starts one");
    same(tree(v->item_at_index(1)), "p1 a0", "and that it does not");
    // a's label (10), four rows (80), b's label...
    same(std::to_string((int)(v->item_at_index(4)->frame.y - v->frame.y)), "100", "row 4 after a's rows and b's label");
    // The labels: a, b and c in the window (c's at 180), and the one held at the top.
    same(std::to_string(v->section_count()), "4", "four label copies");
    v->set_content_y(95.0f);
    frame(s);
    frame(s);
    // b starts at 90 in content, so the held label shows b at the top.
    bool held = false;
    for (dil::Item* k : kids(v))
        if (tree(k) == "[[b]]" && (int)k->frame.y == (int)v->frame.y)
            held = true;
    check(held, "b's label is held at the top");
}

// The y of the copy showing `text`, from the view's top; -1 when none shows it.
int y_of(ui::ViewsTest& s, dil::ListView* v, const std::string& text)
{
    (void)s;
    for (dil::Item* k : kids(v))
        if (tree(k).rfind("[" + text + " ", 0) == 0)
            return (int)(k->frame.y - v->frame.y);
    return -1;
}

void transitions()
{
    ui::ViewsTest s;
    frame(s);
    frame(s);
    dil::ListView* v = view(s, 9);
    dil::Item*     b = child(s, 10);
    same(std::to_string(y_of(s, v, "three")), "40", "three rows");

    // An insert: the rows after it slide down, over 100 ms.
    tap(s, kids(b)[0]);
    same(tree(child(s, 11)), "adds 1 removes 0", "onAdd ran for the inserted row");
    const int mid = y_of(s, v, "two");
    check(mid > 20 && mid < 40, "two is on its way down: " + std::to_string(mid));
    for (int i = 0; i < 20; ++i)
        frame(s);
    same(std::to_string(y_of(s, v, "two")), "40", "two is where it goes");
    same(std::to_string(y_of(s, v, "new")), "20", "and the new row where it was put");

    // A removal: its copy stays while `remove` plays, the rows after slide up.
    tap(s, kids(b)[1]);
    same(tree(child(s, 11)), "adds 1 removes 1", "onRemove ran");
    check(y_of(s, v, "new") == 20, "the removed row's copy is still shown, where it was");
    same(std::to_string(v->dying_count()), "1", "one copy on its way out");
    for (int i = 0; i < 20; ++i)
        frame(s);
    same(std::to_string(v->dying_count()), "0", "and gone once it played");
    same(std::to_string(y_of(s, v, "new")), "-1", "no longer shown");
    same(std::to_string(y_of(s, v, "two")), "20", "two moved up into its place");

    // Held back: delayRemove keeps it past its transition, until let go.
    s.set_hold(true);
    frame(s);
    tap(s, kids(b)[1]);
    for (int i = 0; i < 30; ++i)
        frame(s);
    same(std::to_string(v->dying_count()), "1", "a removal held with delayRemove stays");
    tap(s, kids(b)[2]);
    for (int i = 0; i < 10; ++i)
        frame(s);
    same(std::to_string(v->dying_count()), "0", "and goes once let go");
    same(tree(child(s, 11)), "adds 1 removes 2", "two removals told");
}

void grid_view()
{
    ui::ViewsTest s;
    frame(s);
    frame(s);
    auto* g = static_cast<dil::GridView*>(child(s, 12));
    same(std::to_string(g->columns()), "4", "170 px of 40 px cells: four across");
    same(window(*g), "0..11", "three lines of four");
    same(tree(g->item_at_index(5)), "51", "a cell knows it is current");
    same(tree(g->item_at_index(6)), "60", "and one that is not");
    same(std::to_string((int)(g->item_at_index(6)->frame.x - g->frame.x)), "80", "cell 6 across");
    same(std::to_string((int)(g->item_at_index(6)->frame.y - g->frame.y)), "30", "and down");
    same(std::to_string((int)g->item_at_index(6)->frame.w), "40", "GridView.view.cellWidth");
    same(std::to_string((int)(kids(g)[0]->frame.x - g->frame.x)), "40", "the highlight on cell 5");
    same(std::to_string((int)kids(g)[0]->frame.w), "40", "as wide as a cell");
    same(std::to_string((int)g->content_size().h), "390", "thirteen lines");
}

void int_view()
{
    ui::ViewsTest s;
    frame(s);
    frame(s);
    dil::ListView* v = view(s, 2);
    // 200 px and 40 of cache; rows of 18 and 28 with 2 between: 20 + 30 per pair.
    // 240 px holds rows 0 to 9.
    same(window(*v), "0..9", "the block's copies fill the view and its cache");
    same(tree(v->item_at_index(1)), "[1]", "a copy reads its index");
    same(std::to_string((int)v->item_at_index(1)->frame.h), "28", "odd rows are 28 tall");
    same(std::to_string((int)(v->item_at_index(2)->frame.y - v->frame.y)), "50", "row 2 at 50");

    // positionViewAtIndex from a handler.
    tap(s, kids(child(s, 6))[0]);
    frame(s);
    same(tree(child(s, 5)), "0 1000 10 2 at 12500", "row 500 at the beginning: 250 pairs of 50");
    check(v->copy_at(500) != nullptr, "row 500 has a copy");
    check((int)v->item_at_index(500)->frame.y == (int)v->frame.y, "at the top of the view");

    // indexAt and itemAtIndex.
    tap(s, kids(child(s, 6))[3]);
    same(tree(child(s, 5)).substr(0, 9), "0 1000 10", "the counts again");
    same(tree(child(s, 0)), "row 501 valid true", "indexAt 25 px down is row 501, which has a copy");

    // The count changing.
    s.set_many(5);
    frame(s);
    frame(s);
    same(std::to_string(v->rows), "5", "five rows");
    same(window(*v), "0..4", "the view went back into range: " + window(*v));
}

void list_view()
{
    ui::ViewsTest s;
    frame(s);
    frame(s);
    dil::ListView* v = view(s, 3);
    // 100 px across, cells 25 wide: four.
    same(window(*v), "0..3", "a horizontal view of a list");
    same(tree(v->item_at_index(2)), "[c]", "modelData");
    same(std::to_string((int)(v->item_at_index(2)->frame.x - v->frame.x)), "50", "row 2 at x 50");
    v->set_content_x(150.0f);
    frame(s);
    frame(s);
    same(window(*v), "6..9", "scrolled across");
    same(tree(v->item_at_index(7)), "[h]", "a reused copy shows its new row");
    same(std::to_string(v->live_count() + v->pooled_count()), "4", "reusing: never more than four copies");
    same(tree(child(s, 7)), "pooled 4 reused 4", "each copy said it was pooled, then reused");

    s.set_tags({ "x", "y" });
    frame(s);
    frame(s);
    same(window(*v), "0..1", "the list replaced: " + window(*v));
    same(tree(v->item_at_index(1)), "[y]", "with its new rows");
}

void list_model_view()
{
    ui::ViewsTest s;
    frame(s);
    frame(s);
    dil::ListView* v = view(s, 4);
    same(tree(v), "[apple=1 kiwi=2]", "a ListModel's rows");
    tap(s, kids(child(s, 6))[1]);
    same(tree(v), "[apple=1 kiwi=2 fig=3]", "a row appended by a handler");
    tap(s, kids(child(s, 6))[2]);
    same(tree(v), "[kiwi=2 fig=3]", "a row removed by a handler");
    same(tree(child(s, 5)).substr(0, 8), "0 1000 1", "counts");
}

} // namespace

int main()
{
    model_view();
    sectioned();
    transitions();
    grid_view();
    int_view();
    list_view();
    list_model_view();
    printf("\n%d of %d checks passed\n", checks - failures, checks);
    return failures ? 1 : 0;
}
