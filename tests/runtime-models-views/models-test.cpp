// Drives v9 stage 1's test screen, tests\runtime-models-views\models-test.dil, frame by
// frame, and checks that every kind of model makes, keeps, moves and removes
// copies as its changes say.
//
//   tests\runtime-models-views\models-test.ps1
//
// No window and no GL. Scale is 1, so a dp is a px. Frames are 10 ms apart.
#include "models-test.dil.h"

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

void frame(ui::ModelsTest& s)
{
    g_now += kDt;
    dil::set_frame_time(kDt, g_now);
    dil::Frame f = dil::begin_region(dil::Rect{ 0.0f, 0.0f, 400.0f, 1600.0f }, 1.0f);
    s.build(f.ctx);
    dil::end(f);
}

const std::vector<dil::Item*>& kids(dil::Item* it)
{
    static const std::vector<dil::Item*> none;
    const std::vector<dil::Item*>* k = it->child_list();
    return k ? *k : none;
}

dil::Item* child(ui::ModelsTest& s, size_t i)
{
    return kids(&s.root())[i];
}

std::string text_of(dil::Item* it)
{
    return static_cast<dil::Text*>(it)->text;
}

// The texts a container's copies show, joined: a copy that is a Row shows its
// texts joined by '|'.
std::string shown(dil::Item* container)
{
    std::string out;
    for (dil::Item* k : kids(container))
    {
        if (!out.empty())
            out += ",";
        if (k->child_list())
        {
            std::string row;
            for (dil::Item* t : kids(k))
                row += (row.empty() ? "" : "|") + text_of(t);
            out += row;
        }
        else if (dynamic_cast<dil::Text*>(k))
            out += text_of(k);
        else
            out += "#";
    }
    return out;
}

// A model app code owns and announces changes to by hand, as a real one would.
class Book : public dil::Model<ui::Contact>
{
public:
    int count() const override { return (int)rows.size(); }
    const ui::Contact& row(int i) const override { return rows[(size_t)i]; }

    std::vector<ui::Contact> rows;
};

ui::Contact person(const char* name, const char* phone, bool tall = false)
{
    ui::Contact c;
    c.name  = name;
    c.phone = phone;
    c.tall  = tall;
    return c;
}

void run_command(ui::ModelsTest& s, int n)
{
    s.set_command(n);
    frame(s);
    s.set_command(0);
    frame(s);
}

} // namespace

int main()
{
    ui::ModelsTest s;
    frame(s);

    // ---- a model<T> ------------------------------------------------------------
    dil::Item* people = child(s, 1);
    same(shown(people), "", "no model: no copies");
    same(text_of(child(s, 0)), "0/2/2/", "counts with no model");

    Book book;
    book.rows = { person("Ada", "100"), person("Bob", "200"), person("Cy", "300") };
    s.set_contacts(&book);
    frame(s);
    same(shown(people), "0:Ada|100,1:Bob|200,2:Cy|300", "a model given: one copy a row");
    same(text_of(child(s, 0)), "3/2/2/Ada", "counts see the model");
    same(text_of(child(s, 2)), "60", "the column is three rows of 20");

    dil::Item* bob = kids(people)[1];
    book.rows.insert(book.rows.begin() + 1, person("Xi", "150"));
    book.inserted(1, 1);
    frame(s);
    same(shown(people), "0:Ada|100,1:Xi|150,2:Bob|200,3:Cy|300", "a row inserted");
    check(kids(people)[2] == bob, "Bob keeps his copy across an insert");
    same(text_of(child(s, 0)), "4/2/2/Ada", "count after insert");

    book.rows.erase(book.rows.begin());
    book.removed(0, 0);
    frame(s);
    same(shown(people), "0:Xi|150,1:Bob|200,2:Cy|300", "a row removed");
    check(kids(people)[1] == bob, "Bob keeps his copy across a remove");
    same(text_of(child(s, 0)), "3/2/2/Xi", "get(0) follows the model");

    // A change says which fields: the name is changed but only the phone is
    // announced, so the name shown stays what it was.
    book.rows[1].name  = "Bobby";
    book.rows[1].phone = "222";
    book.changed(1, 1, ui::Contact::F_phone);
    frame(s);
    same(shown(people), "0:Xi|150,1:Bob|222,2:Cy|300", "only the announced field is read again");
    book.changed(1, 1, ui::Contact::F_name);
    frame(s);
    same(shown(people), "0:Xi|150,1:Bobby|222,2:Cy|300", "then the name");

    // A change that makes a copy taller is heard by what reads the column.
    book.rows[2].tall = true;
    book.changed(2, 2, ui::Contact::F_tall);
    frame(s);
    same(text_of(child(s, 2)), "80", "a taller row: the column height label follows in the frame");

    // Moves: rows 0..1 to 1.
    std::vector<ui::Contact> moved = { book.rows[2], book.rows[0], book.rows[1] };
    book.rows = moved;
    book.moved(0, 1, 1);
    frame(s);
    same(shown(people), "0:Cy|300,1:Xi|150,2:Bobby|222", "rows moved");
    check(kids(people)[2] == bob, "Bob's copy moved with his row");

    // Many notices in one frame, and notices that are wrong: the copies end up
    // matching the model either way.
    for (int i = 0; i < 5; ++i)
    {
        book.rows.push_back(person("N", "0"));
        book.inserted(book.count() - 1, book.count() - 1);
    }
    book.rows.erase(book.rows.begin() + 3, book.rows.begin() + 5);
    book.removed(3, 4);
    frame(s);
    check(kids(people).size() == 6, "five appended and two removed in one frame: six copies");
    book.rows.push_back(person("Late", "9"));
    book.removed(0, 0);   // a lie: a row was added, not removed
    frame(s);
    check(kids(people).size() == 7, "a wrong notice is repaired by starting again");
    same(text_of(kids(kids(people)[6])[0]), "6:Late", "and the rows are right");

    // A long run of notices is folded into one reset.
    for (int i = 0; i < 300; ++i)
        book.changed(i % 7, i % 7, ui::Contact::F_phone);
    for (int i = 0; i < 300; ++i)
    {
        book.rows.push_back(person("M", "1"));
        book.inserted(book.count() - 1, book.count() - 1);
    }
    frame(s);
    check((int)kids(people).size() == book.count(), "300 inserts in a frame");

    // A reset, and another model.
    book.rows = { person("R", "1") };
    book.reset();
    frame(s);
    same(shown(people), "0:R|1", "reset");

    Book other;
    other.rows = { person("O1", "a"), person("O2", "b") };
    s.set_contacts(&other);
    frame(s);
    same(shown(people), "0:O1|a,1:O2|b", "a different model starts again");
    same(text_of(child(s, 0)), "2/2/2/O1", "counts follow the new model");

    // A model destroyed while followed takes its copies with it.
    {
        Book gone;
        gone.rows = { person("G", "g") };
        s.set_contacts(&gone);
        frame(s);
        same(shown(people), "0:G|g", "a short-lived model");
    }
    s.set_contacts(nullptr);
    frame(s);
    same(shown(people), "", "no model again");
    same(text_of(child(s, 0)), "0/2/2/", "counts with no model again");
    s.set_contacts(&book);
    frame(s);

    // ---- a ListModel ------------------------------------------------------------
    dil::Item* fruit = child(s, 3);
    same(shown(fruit), "0:Apple=2,1:Kiwi=1", "a ListModel's ListElements");
    dil::Item* kiwi = kids(fruit)[1];
    run_command(s, 1);
    same(shown(fruit), "0:Apple=2,1:Kiwi=1,2:Fig=3", "append");
    same(text_of(child(s, 0)), "1/3/3/R", "ListModel and Repeater counts");
    run_command(s, 2);
    same(shown(fruit), "0:Date=4,1:Apple=2,2:Kiwi=1,3:Fig=3", "insert at 0");
    check(kids(fruit)[2] == kiwi, "Kiwi keeps its copy");
    run_command(s, 3);
    same(shown(fruit), "0:Date=4,1:Kiwi=1,2:Fig=3", "remove(1)");
    run_command(s, 4);
    same(shown(fruit), "0:Kiwi=1,1:Fig=3,2:Date=4", "move(0, 2, 1)");
    check(kids(fruit)[0] == kiwi, "Kiwi's copy moved to the front");
    run_command(s, 5);
    same(shown(fruit), "0:Kiwi=40,1:Fig=3,2:Date=4", "setProperty");
    run_command(s, 6);
    same(shown(fruit), "0:Kiwi=40,1:Lime=3,2:Date=4", "set with some roles keeps the rest");

    // A copy's own handler removes its row.
    frame(s);
    const dil::Rect r = kids(fruit)[1]->frame;
    dil::input::press(1, r.x + 3.0f, r.y + r.h * 0.5f, g_now);
    frame(s);
    dil::input::release(1, r.x + 3.0f, r.y + r.h * 0.5f, g_now);
    frame(s);
    frame(s);
    same(shown(fruit), "0:Kiwi=40,1:Date=4", "a row removed by its own copy's handler");

    run_command(s, 7);
    same(shown(fruit), "", "clear");
    same(text_of(child(s, 0)), "1/0/0/R", "counts after clear");
    run_command(s, 1);
    same(shown(fruit), "0:Fig=3", "append after clear");

    // ---- a list<T> property -------------------------------------------------------
    dil::Item* tags = child(s, 4);
    same(shown(tags), "0t0,1t1", "a list property");
    dil::Item* t1 = kids(tags)[1];
    run_command(s, 11);
    same(shown(tags), "0t0,1t1,2t2", "append");
    check(kids(tags)[1] == t1, "t1 keeps its copy on append");
    run_command(s, 12);
    same(shown(tags), "0t1,1t2", "removeAt(0)");
    check(kids(tags)[0] == t1, "t1 keeps its copy on removeAt");
    run_command(s, 13);
    same(shown(tags), "0zz,1t2", "xs[0] = v");
    check(kids(tags)[0] == t1, "a changed element keeps its copy");
    run_command(s, 14);
    same(shown(tags), "", "clear");
    run_command(s, 15);
    same(shown(tags), "0a,1b,2c,3d", "a whole new list");
    s.set_tags({ "only" });
    frame(s);
    same(shown(tags), "0only", "set from C++");

    // ---- an int, a list that is not a property, and rows compiled in ------------
    dil::Item* dots = child(s, 5);
    check(kids(dots).size() == 2, "two dots");
    s.set_dots(5);
    frame(s);
    check(kids(dots).size() == 5, "five dots");
    check(static_cast<dil::Rectangle*>(kids(dots)[0])->color.u32() !=
              static_cast<dil::Rectangle*>(kids(dots)[1])->color.u32(),
          "the first dot is the one `index == 0` picks");
    s.set_dots(-3);
    frame(s);
    check(kids(dots).empty(), "a negative count is none");

    dil::Item* pick = child(s, 6);
    same(shown(pick), "0s", "a list worked out while running");
    s.set_flip(true);
    frame(s);
    same(shown(pick), "0p,1q,2r", "and worked out again");

    same(shown(child(s, 7)), "one,two,three", "a ListModel nothing changes");
    check(static_cast<dil::Text*>(kids(child(s, 7))[1])->color.u32() ==
              dil::Color::rgba(0, 255, 0, 255).u32(),
          "a role written as colours is a colour");

    printf("\n%d of %d checks passed\n", checks - failures, checks);
    return failures ? 1 : 0;
}
