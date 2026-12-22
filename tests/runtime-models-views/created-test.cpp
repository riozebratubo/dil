// Drives v9 stage 3's test screen, tests\runtime-models-views\created-test.dil, frame by frame:
// instances created, changed, moved and destroyed while running, from DIL
// statements and from C++.
//
//   tests\runtime-models-views\screen-test.ps1 -Name created-test
//
// No window and no GL. Scale is 1, so a dp is a px. Frames are 10 ms apart.
#include "created-test.dil.h"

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

dil::Item* button(ui::CreatedTest& s, size_t i)
{
    return kids(child(s, 3))[i];
}

enum
{
    kAdd, kFirst, kRemove, kBump, kRename, kMove, kClear, kSide, kMute, kNote, kStale
};

std::string status(ui::CreatedTest& s)
{
    return tree(child(s, 0));
}

void statements()
{
    ui::CreatedTest s;
    frame(s);
    dil::Item* board = child(s, 1);
    dil::Item* side  = child(s, 2);
    same(tree(board), "[]", "an empty board");
    same(tree(child(s, 5)), "count 0 kids 0", "nothing created");

    tap(s, button(s, kAdd));
    same(status(s), "added n#1 valid true", "created, given its properties, called and read at once");
    same(tree(board), "[[n#1:0]]", "a card in the board");
    same(tree(child(s, 5)), "count 1 kids 1", "bindings over count and children");
    check(kids(board)[0]->frame.h == 10.0f && kids(board)[0]->frame.w == 40.0f,
          "a created card is laid out");

    tap(s, button(s, kAdd));
    tap(s, button(s, kFirst));
    same(status(s), "first f#3", "a property written through a local handle");
    same(tree(board), "[[f#3:0] [n#1:0] [n#2:0]]", "created at an index");
    same(tree(child(s, 5)), "count 3 kids 3", "the count follows");
    check(kids(board)[1]->frame.y == kids(board)[0]->frame.y + 10.0f, "the column places them in order");

    tap(s, button(s, kBump));
    same(status(s), "bumped to 2, twice 0",
         "a function through a handle returns; a derived property reads its last recompute");
    same(tree(board), "[[f#3:0] [n#1:0] [n#2:2]]", "what the function wrote shows");
    check(kids(board)[2]->frame.h == 12.0f, "and changes the card's size");

    tap(s, button(s, kRename));
    same(status(s), "renamed 3", "every child written through children");
    same(tree(board), "[[r#3:0] [r#1:0] [r#2:2]]", "renamed");

    tap(s, button(s, kMove));
    same(status(s), "moved r#3", "moved by writing parent");
    same(tree(board), "[[r#1:0] [r#2:2]]", "gone from the board");
    same(tree(side), "[[r#3:0]]", "into the side row");
    same(tree(child(s, 5)), "count 2 kids 2", "the board's count follows a move");

    tap(s, button(s, kSide));
    same(status(s), "side 1 1", "an Item handle cast with as");

    // From C++: a Tag into the side row, through the generated accessor.
    dil::Handle<ui::Tag> tag = s.create<ui::Tag>(s.side());
    check(tag.valid(), "a C++ handle is valid");
    tag.get()->set_word("cpp");
    frame(s);
    same(tree(side), "[[r#3:0] [cpp]]", "created from C++");
    tap(s, button(s, kSide));
    same(status(s), "side 2 101", "C++'s Tag and DIL's Card told apart");

    tap(s, button(s, kRemove));
    same(status(s), "destroyed, still valid this frame true", "destroy() waits for the end of the frame");
    same(tree(board), "[[r#1:0]]", "but the card is out of its container at once");
    same(tree(child(s, 5)), "count 1 kids 1", "and out of the count");

    tap(s, button(s, kStale));
    same(status(s), "stale false '' 0", "a stale handle reads defaults and calls nothing");

    const size_t made_before = dil::pool_of<ui::Card>().made();
    tap(s, button(s, kClear));
    same(status(s), "cleared 0", "cleared");
    same(tree(board), "[]", "the board is empty");
    same(tree(child(s, 5)), "count 0 kids 0", "count and children empty");
    check(dil::pool_of<ui::Card>().made() == made_before, "clearing makes nothing");

    s.destroy(tag);
    frame(s);
    check(!tag.valid(), "a handle destroyed from C++ is stale after the frame");
    same(tree(side), "[[r#3:0]]", "the Tag is gone");
}

void in_copies()
{
    ui::CreatedTest s;
    frame(s);
    dil::Item* rows = child(s, 4);
    same(tree(rows), "[[a:0] [b:0]]", "two rows, nothing in them");
    tap(s, kids(kids(rows)[1])[0]);
    tap(s, kids(kids(rows)[1])[0]);
    tap(s, kids(kids(rows)[0])[0]);
    same(tree(rows), "[[a:1 [a#3:0]] [b:2 [b#1:0] [b#2:0]]]",
         "each copy creates into its own row, and its binding counts them");
    check(kids(kids(rows)[1])[2]->frame.x == 40.0f + kids(kids(rows)[1])[1]->frame.x, "laid out in the row");

    // A copy going takes what was created into it along. Assigning the whole
    // list starts every copy again, so all three go.
    const size_t dropped = dil::pool_of<ui::Card>().dropped();
    s.set_rows({ "a" });
    frame(s);
    same(tree(rows), "[[a:0]]", "the rows made again");
    check(dil::pool_of<ui::Card>().dropped() == dropped + 3, "the cards were destroyed with their copies");
}

// A card's signal, connected through its handle.
void signals()
{
    ui::CreatedTest s;
    frame(s);
    dil::Item* board = child(s, 1);
    tap(s, button(s, kAdd));
    tap(s, button(s, kAdd));
    same(tree(board), "[[n#1:0] [n#2:0]]", "two cards");
    const int serials = s.serials();

    tap(s, kids(kids(board)[0])[0]);
    same(status(s), "closed n#1 by tap 1", "the signal reached the function, with its sender and argument");
    same(tree(board), "[[n#2:0]]", "which destroyed the sender");
    check(s.serials() == serials + 100, "a second function connected hears it too, once");

    // Disconnected from one function, the other still hears it.
    tap(s, button(s, kMute));
    same(status(s), "muted " + std::to_string(serials + 100), "disconnected");
    tap(s, kids(kids(board)[0])[0]);
    same(status(s), "muted " + std::to_string(serials + 100), "the disconnected function is not called");
    check(s.serials() == serials + 200, "the other one is");
    same(tree(board), "[[n#2:0]]", "and the card stays");
}

// Copies of an inline Component, created into a row.
void inline_component()
{
    ui::CreatedTest s;
    frame(s);
    dil::Item* notes = child(s, 6);
    same(tree(notes), "[]", "no notes");
    tap(s, button(s, kNote));
    same(status(s), "note b 7 1 true", "created, written, read and cast back through handles");
    same(tree(notes), "[[b7/0]]", "the copy shows what it was given and reads the component");
    check(notes->frame.h == 8.0f, "and is laid out");

    // The component's state changing reaches a created copy.
    tap(s, button(s, kAdd));
    same(tree(notes), "[[b7/1]]", "a created copy hears the component's writes");
    tap(s, button(s, kNote));
    same(tree(notes), "[[b7/1] [b7/1]]", "two notes");
    same(status(s), "note b 7 2 true", "the count follows");
}

// A Loader's item and a Repeater's onItemAdded item, as handles.
void items()
{
    ui::CreatedTest s;
    frame(s);
    frame(s);
    dil::Item* loaded = child(s, 7);
    same(tree(loaded), "[loaded small#1 3 [[small#1:3]] [rep0#10:0] [rep1#10:0]]",
         "onLoaded called and read the Card through the item; onItemAdded renamed each copy");
    tap(s, kids(loaded)[0]);
    frame(s);
    same(tree(kids(loaded)[0]), "loaded big#2 3", "the other Component's Card, through the same item");
}

// Cards made and destroyed over and over reuse the pool's memory.
void churn()
{
    ui::CreatedTest s;
    frame(s);
    size_t allocated = 0;
    for (int cycle = 0; cycle < 3; ++cycle)
    {
        for (int i = 0; i < 100; ++i)
            tap(s, button(s, kAdd));
        same(tree(child(s, 5)), "count 100 kids 100", "a hundred cards, cycle " + std::to_string(cycle));
        tap(s, button(s, kClear));
        same(tree(child(s, 5)), "count 0 kids 0", "none after clearing, cycle " + std::to_string(cycle));
        frame(s);
        if (cycle == 0)
            allocated = dil::pool_of<ui::Card>().allocated();
        else
            check(dil::pool_of<ui::Card>().allocated() == allocated,
                  "no new memory in cycle " + std::to_string(cycle));
    }
    check(dil::pool_of<ui::Card>().spare() >= 100, "the pool keeps what the cycle used");
}

// A screen destroyed with cards still in it destroys them.
void teardown()
{
    const size_t dropped = dil::pool_of<ui::Card>().dropped();
    {
        ui::CreatedTest s;
        frame(s);
        tap(s, button(s, kAdd));
        tap(s, button(s, kAdd));
    }
    check(dil::pool_of<ui::Card>().dropped() == dropped + 2, "destroyed with the screen");
}

} // namespace

int main()
{
    statements();
    in_copies();
    signals();
    inline_component();
    items();
    churn();
    teardown();
    printf("\n%d of %d checks passed\n", checks - failures, checks);
    return failures ? 1 : 0;
}
