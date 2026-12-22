// Placement work a frame is spared, and that what it spares still comes out
// right (2026-10-31: an app's grid placed all its rows 3-4 times a scrolling
// frame on the phone's small cores). dil::counters() says which way a frame
// went: a full placement of every row (view_places), a touch-up of the copies
// that changed (view_touch_ups), a recompute after Dil.callLater() work
// (later_recomputes) -- so a change that quietly sends every frame the long
// way round again fails here, not only on the phone.
//
//   .\tests\runtime-models-views\placement-dtest.ps1
#include "placement-test.dil.h"

#include "dil/runtime/dil_reflect.h"
#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <string>
#include <vector>

using dil::test::Screen;

namespace {

dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 400.0f;
    o.height = 600.0f;
    o.scale  = 1.0f;
    o.dt     = 0.016f;
    return o;
}

class Tiles : public dil::Model<ui::Tile>
{
public:
    int count() const override { return (int)rows.size(); }
    const ui::Tile& row(int i) const override { return rows[(size_t)i]; }
    std::vector<ui::Tile> rows;
};

void fill(Tiles& t)
{
    for (int i = 0; i < 40; ++i)
    {
        ui::Tile r;
        r.name = "t" + std::to_string(i);
        r.wide = 10;
        r.tall = 30;
        t.rows.push_back(r);
    }
}

const std::vector<dil::Item*>& kids(const dil::Item* it)
{
    static const std::vector<dil::Item*> none;
    const std::vector<dil::Item*>* k = const_cast<dil::Item*>(it)->child_list();
    return k ? *k : none;
}

dil::ListView* view(Screen<ui::PlacementTest>& s, size_t i)
{
    return static_cast<dil::ListView*>(kids(&s.root())[i]);
}

std::string rect(const dil::Rect& r)
{
    char b[96];
    snprintf(b, sizeof b, "%g,%g %gx%g", r.x, r.y, r.w, r.h);
    return b;
}

// Every copy's frame, row by row.
std::string frames(const dil::ListView& v)
{
    std::string out;
    for (int r = 0; r < v.rows; ++r)
        if (const dil::Item* it = v.item_at_index(r))
            out += std::to_string(r) + "@" + rect(it->frame) + " ";
    return out;
}

// What the last frame did, as "places P, touch-ups T".
std::string ways()
{
    const dil::Counters& k = dil::counters();
    return "places " + std::to_string(k.view_places) + ", touch-ups " + std::to_string(k.view_touch_ups);
}

void same(const std::string& got, const std::string& want, const std::string& what)
{
    EXPECT2(got == want, what + " (got '" + got + "', want '" + want + "')");
}

void ready(Screen<ui::PlacementTest>& s, Tiles& tiles)
{
    fill(tiles);
    s->set_tiles(&tiles);
    s.frames(3);
}

} // namespace

// A row given data its bindings turn into what they already were: nothing is
// written, nothing marked -- not the copy, not the view, not the screen.
DIL_TEST(Placement, unchanged_binding_marks_nothing)
{
    Screen<ui::PlacementTest> s(opts());
    Tiles tiles;
    ready(s, tiles);

    dil::ListView* g = view(s, 0);
    dil::Item* cell = g->item_at_index(1);
    EXPECT2(cell != nullptr, "row 1 has a copy");
    const dil::Item* box = kids(cell)[0];
    same(rect(box->frame), rect(dil::Rect{ cell->frame.x + 2, cell->frame.y + 2, 96, 96 }), "margins 2");

    // `wide` 10 -> 50: `model.wide > 100 ? 4 : 2` is still 2.
    tiles.rows[1].wide = 50;
    tiles.changed(1, 1, ui::Tile::F_wide);
    const unsigned long long before = dil::relayout_count();
    s.frame();
    EXPECT2(dil::relayout_count() == before,
            "no relayout() for a margin that came out the same (" +
                std::to_string(dil::relayout_count() - before) + ")");
    // A change of data only: no row moves, nothing is placed again (the views
    // that were told look their copies over, and find nothing marked).
    EXPECT2(dil::counters().view_places == 0, "a data change that marks nothing places no rows: " + ways());

    // 50 -> 200: 4 now, and laid out at once, by a touch-up.
    tiles.rows[1].wide = 200;
    tiles.changed(1, 1, ui::Tile::F_wide);
    s.frame();
    same(rect(box->frame), rect(dil::Rect{ cell->frame.x + 4, cell->frame.y + 4, 92, 92 }),
         "a margin that changed is laid out in the same frame");
    EXPECT2(dil::counters().view_places == 0 && dil::counters().view_touch_ups >= 1,
            "...by touching the copy up, not placing every row: " + ways());
}

// A copy's content changing size inside a cell of fixed size -- through a
// property of the screen every copy reads, not the model: arranged again where
// it is, in the frame it changed, and nothing else moves.
DIL_TEST(Placement, copy_content_touched_up_in_place)
{
    Screen<ui::PlacementTest> s(opts());
    Tiles tiles;
    ready(s, tiles);

    dil::ListView* g = view(s, 0);
    const std::string where = frames(*g);
    dil::Item* cell = g->item_at_index(5);
    const dil::Item* label = kids(cell)[1];
    const dil::Item* bar   = kids(cell)[2];
    const float short_w = label->frame.w;
    EXPECT2(bar->frame.w == short_w + 10.0f, "the bar is the label's width and 10");

    s->set_suffix(" wide");
    s.frame();
    EXPECT2(label->frame.w > short_w + 10.0f && label->frame.w < 90.0f, "the label grew, inside its cell");
    EXPECT2(bar->frame.w == label->frame.w + 10.0f,
            "the bar follows the label in the same frame (" + std::to_string(bar->frame.w) + " vs " +
                std::to_string(label->frame.w) + ")");
    same(frames(*g), where, "every cell where it was");
    EXPECT2(dil::counters().view_places == 0 && dil::counters().view_touch_ups >= 1,
            "touched up, not placed again: " + ways());

    // A frame with nothing new: neither.
    s.frame();
    same(ways(), "places 0, touch-ups 0", "an idle frame places nothing");

    // Scrolled: placed (the window moved); and back, where a full placement puts them.
    g->set_content_y(150.0f);
    s.frame();
    EXPECT2(dil::counters().view_places >= 1, "a scroll places the rows: " + ways());
    s.frame();
    g->set_content_y(0.0f);
    s.frames(2);
    same(frames(*g), where, "the same places after a scroll there and back");
}

// A row that changes size in a list: the rows under it move, in that frame.
DIL_TEST(Placement, row_size_change_moves_rows_below)
{
    Screen<ui::PlacementTest> s(opts());
    Tiles tiles;
    ready(s, tiles);

    dil::ListView* l = view(s, 1);
    const float y2 = l->item_at_index(2)->frame.y;
    tiles.rows[1].tall = 70;
    tiles.changed(1, 1, ui::Tile::F_tall);
    s.frame();
    EXPECT2(l->item_at_index(1)->frame.h == 70.0f, "row 1 is 70 tall");
    EXPECT2(l->item_at_index(2)->frame.y == y2 + 40.0f,
            "row 2 moved down by 40 (" + std::to_string(l->item_at_index(2)->frame.y - y2) + ")");
    EXPECT2(dil::counters().view_places >= 1, "a row of a new size places the rows: " + ways());
}

// The list's header changing across the list only: touched up where it is;
// the highlight still follows the current row.
DIL_TEST(Placement, header_and_highlight)
{
    Screen<ui::PlacementTest> s(opts());
    Tiles tiles;
    ready(s, tiles);

    dil::ListView* l = view(s, 1);
    dil::Item* head = l->header;
    EXPECT2(head != nullptr, "the list has a header");
    const std::string rows_at = frames(*l);
    const dil::Rect   was     = head->frame;

    s->set_headText("a longer head");
    s.frame();
    EXPECT2(head->frame.w > was.w && head->frame.h == was.h && head->frame.y == was.y,
            "the header is wider, where it was: " + rect(head->frame) + " was " + rect(was));
    same(frames(*l), rows_at, "no row moved");
    EXPECT2(dil::counters().view_places == 0, "touched up, not placed again: " + ways());

    // The highlight goes to the current row, as before.
    l->set_current_index(3);
    s.frames(60);
    const dil::Item* hl  = l->highlight;
    const dil::Item* row = l->item_at_index(3);
    EXPECT2(hl && row && hl->frame.y == row->frame.y && hl->frame.h == row->frame.h,
            "the highlight is on row 3: " + (hl ? rect(hl->frame) : std::string("none")) + " vs " +
                (row ? rect(row->frame) : std::string("none")));
}

// A TableView's cell and a PathView's copy whose content changes: touched up
// in place, in the frame it changed -- the cell in its column and row, the copy
// centred again on its point.
DIL_TEST(Placement, table_and_path_touched_up)
{
    Screen<ui::PlacementTest> s(opts());
    Tiles tiles;
    ready(s, tiles);

    dil::Item* table = kids(&s.root())[4];
    dil::Item* path  = kids(&s.root())[5];
    EXPECT2(!kids(table).empty() && !kids(path).empty(), "the table and the path have copies");
    dil::Item*      cell     = kids(table)[0];
    const dil::Rect cell_was = cell->frame;
    const dil::Item* text    = kids(cell)[0];
    const dil::Item* bar     = kids(cell)[1];
    dil::Item*      card     = kids(path)[0];
    const dil::Rect card_was = card->frame;

    s->set_suffix(" wide");
    s.frame();
    same(rect(cell->frame), rect(cell_was), "the cell where it was");
    EXPECT2(bar->frame.w == text->frame.w + 10.0f && text->frame.w > 20.0f,
            "the cell's bar follows its text in the same frame: " + rect(bar->frame) + " / " + rect(text->frame));
    EXPECT2(card->frame.w > card_was.w &&
                card->frame.x + card->frame.w * 0.5f == card_was.x + card_was.w * 0.5f &&
                card->frame.y == card_was.y,
            "the card is wider, centred where it was: " + rect(card->frame) + " was " + rect(card_was));
    EXPECT2(dil::counters().view_places == 0 && dil::counters().view_touch_ups >= 3,
            "grid, table and path touched up, none placed again: " + ways());
}

// A field of the view a placement reads, written from C++ with no relayout():
// the next placement is a full one, never a touch-up that keeps the old
// places (ListView::place_key()). A new field a placement reads belongs in
// the key and here.
DIL_TEST(Placement, fields_written_from_cpp)
{
    Screen<ui::PlacementTest> s(opts());
    Tiles tiles;
    ready(s, tiles);
    dil::ListView* l = view(s, 1);

    // Nothing written: a touch-up.
    l->copies_changed();
    s.frame();
    same(ways(), "places 0, touch-ups 1", "nothing written, a touch-up");

    struct Field
    {
        const char* name;
        void (*write)(dil::ListView&);
    };
    const Field fields[] = {
        { "spacing", [](dil::ListView& v) { v.spacing += 1.0f; } },
        { "cache_buffer", [](dil::ListView& v) { v.cache_buffer += 50.0f; } },
        { "margin_top", [](dil::ListView& v) { v.margin_top += 1.0f; } },
        { "margin_bottom", [](dil::ListView& v) { v.margin_bottom += 1.0f; } },
        { "margin_left", [](dil::ListView& v) { v.margin_left += 1.0f; } },
        { "margin_right", [](dil::ListView& v) { v.margin_right += 1.0f; } },
        { "fixed_size", [](dil::ListView& v) { v.fixed_size = v.fixed_size < 0.0f ? 40.0f : -1.0f; } },
        { "preferred_highlight_begin", [](dil::ListView& v) { v.preferred_highlight_begin += 1.0f; } },
        { "preferred_highlight_end", [](dil::ListView& v) { v.preferred_highlight_end += 1.0f; } },
        { "highlight_range_mode", [](dil::ListView& v) { v.highlight_range_mode = v.highlight_range_mode ? 0 : 1; } },
        { "section_labels", [](dil::ListView& v) { v.section_labels ^= 1; } },
        { "header_positioning", [](dil::ListView& v) { v.header_positioning = v.header_positioning ? 0 : 1; } },
        { "footer_positioning", [](dil::ListView& v) { v.footer_positioning = v.footer_positioning ? 0 : 1; } },
        { "highlight_follows_current_item",
          [](dil::ListView& v) { v.highlight_follows_current_item = !v.highlight_follows_current_item; } },
        { "vertical", [](dil::ListView& v) { v.vertical = !v.vertical; } },
    };
    for (const Field& f : fields)
    {
        f.write(*l);
        l->copies_changed();
        s.frame();
        EXPECT2(dil::counters().view_places >= 1,
                std::string(f.name) + " written from C++: a full placement (" + ways() + ")");
        f.write(*l);   // a toggle back where it was; a length one step further
        s.frames(2);
    }
}

// With no screen reader running, a copy's Accessible.name is not worked out;
// when one starts, every name is, in the next frame.
DIL_TEST(Placement, names_only_while_read)
{
    Screen<ui::PlacementTest> s(opts());
    Tiles tiles;
    ready(s, tiles);

    dil::ListView* g = view(s, 0);
    dil::Item* cell = g->item_at_index(3);
    EXPECT2(cell && cell->accessible, "row 3 has a copy with Accessible.*");
    same(cell->accessible->name, "tile t3", "named while names are wanted (the default)");

    dil::a11y::set_names_wanted(false);
    tiles.rows[3].name = "renamed";
    tiles.changed(3, 3, ui::Tile::F_name);
    s.frame();
    same(cell->accessible->name, "tile t3", "not worked out while nothing reads it");
    same(kids(cell)[1]->accessible ? "" : static_cast<const dil::Text*>(kids(cell)[1])->text, "renamed",
         "the row's other bindings are, as ever");

    dil::a11y::set_names_wanted(true);
    s.frame();
    same(cell->accessible->name, "tile renamed", "worked out in the next frame once a reader runs");
    same(g->item_at_index(4)->accessible->name, "tile t4", "and the others are still right");
}

// A computed global read by a component at rest: a setter, and the screen it
// reads, both reach it in the next frame (dil::globals_epoch()).
DIL_TEST(Placement, globals_reach_components_at_rest)
{
    Screen<ui::PlacementTest> s(opts());
    s.frames(3);
    const dil::Text* said = static_cast<const dil::Text*>(kids(&s.root())[6]);
    same(said->text.substr(0, 3), "t1 ", "Tune.scaled is 1");
    const unsigned long long before = dil::flush_skips();
    s.frame();
    EXPECT2(dil::flush_skips() > before, "the queuer is at rest");

    ui::Tune::set_base(2);
    s.frame();
    same(said->text.substr(0, 3), "t2 ", "a global's setter reaches it");

    dil::screen::set_font_scale(2.0f);
    s.frame();
    same(said->text.substr(0, 3), "t4 ", "and the screen a computed global reads");

    dil::screen::set_font_scale(1.0f);   // process-wide: back for what runs after
    ui::Tune::set_base(1);
    s.frame();
    same(said->text.substr(0, 3), "t1 ", "and back");
}

// Hidden, a component is not laid out and its sync may be left out; resized
// while hidden and shown again, what it reads of its own size is right in the
// frame it shows (dil_sync_if_, dil_geo_moved_).
DIL_TEST(Placement, hidden_component_reads_its_size_on_showing)
{
    Screen<ui::PlacementTest> s(opts());
    s.frames(3);
    const dil::Text* said = static_cast<const dil::Text*>(kids(&s.root())[6]);
    same(said->text.substr(said->text.find(" w")), " w2", "1 wide: wide 2");
    s->set_qWidth(5.0f);
    s.frame();
    same(said->text.substr(said->text.find(" w")), " w10", "resized while shown: in that frame");

    s->set_qShown(false);
    s.frames(3);
    s->set_qWidth(7.0f);
    s.frames(3);
    s->set_qShown(true);
    // In the frame it shows. What an instance works out from its own laid-out
    // size used to reach its holder's bindings a frame late, shown all along or
    // not (as at HEAD, 2026-10-31); the geometry step now polls it again.
    s.frame();
    same(said->text.substr(said->text.find(" w")), " w14", "shown again: 7 wide, wide 14");
}

// A component whose block follows a model rests, and a notice from the model
// wakes it (ModelQueue::wake): the row's copy shows the new name that frame.
DIL_TEST(Placement, model_notice_wakes_a_resting_component)
{
    Screen<ui::PlacementTest> s(opts());
    Tiles tiles;
    ready(s, tiles);
    dil::Item* shelf = kids(&s.root())[7];
    dil::Item* column = kids(shelf)[1];
    const dil::Text* first = static_cast<const dil::Text*>(kids(column)[0]);
    same(first->text, "t0", "the shelf's first row");

    const unsigned long long before = dil::flush_skips();
    s.frame();
    EXPECT2(dil::flush_skips() > before, "an idle frame: components at rest");

    tiles.rows[0].name = "renamed";
    tiles.changed(0, 0, ui::Tile::F_name);
    s.frame();
    same(first->text, "renamed", "a model's notice reaches the resting shelf in that frame");
}

// Something created into a resting component wakes it (Created::add): what it
// works out from its children is read that frame.
DIL_TEST(Placement, creating_wakes_a_resting_component)
{
    Screen<ui::PlacementTest> s(opts());
    s.frames(3);
    const dil::Text* said = static_cast<const dil::Text*>(kids(&s.root())[9]);
    same(said->text.substr(0, 2), "m0", "no marks yet");
    s.call(&ui::PlacementTest::fn_makeMark);
    same(said->text.substr(0, 2), "m1", "one mark, counted");
    s.call(&ui::PlacementTest::fn_makeMark);
    same(said->text.substr(0, 2), "m2", "two");
}

// A holder hidden -- the shelf, which polls a model and so syncs every frame --
// hands it down: the quiet Tag inside leaves its sync out while no global moves,
// and still hears one that does.
DIL_TEST(Placement, hidden_holder_spares_quiet_children)
{
    Screen<ui::PlacementTest> s(opts());
    Tiles tiles;
    ready(s, tiles);
    const dil::Text* said = static_cast<const dil::Text*>(kids(&s.root())[9]);
    same(said->text.substr(said->text.find(' ') + 1), "s1", "the tag says s1");

    s->set_shelfShown(false);
    s.frames(2);
    const unsigned long long before = dil::sync_skips();
    s.frame();
    EXPECT2(dil::sync_skips() > before, "the hidden shelf's tag skipped its sync");

    ui::Tune::set_base(3);
    s.frames(2);
    same(said->text.substr(said->text.find(' ') + 1), "s3", "a global moved: heard while hidden");
    s->set_shelfShown(true);
    s.frames(2);
    same(said->text.substr(said->text.find(' ') + 1), "s3", "and shown again");
    ui::Tune::set_base(1);   // process-wide: back for what runs after
    s.frame();
}

// A held component's Dil.callLater() work is still read by its holder: the
// holder recomputes when some ran, and only then.
DIL_TEST(Placement, held_later_work_reaches_holder)
{
    Screen<ui::PlacementTest> s(opts());
    s.frames(2);
    const dil::Text* shown = static_cast<const dil::Text*>(kids(&s.root())[3]);
    same(shown->text, "v0 d0", "nothing queued yet");
    s.frame();
    EXPECT2(dil::counters().later_recomputes == 0, "no queued work, no recompute for it");

    s.call(&ui::PlacementTest::fn_pokeQueuer);
    same(shown->text, "v1 d0", "the queued work ran, and the holder read it");
    s.frames(3);
    same(shown->text, "v1 d0", "once");
    EXPECT2(dil::counters().later_recomputes == 0, "and nothing after");
}

// A held component with nothing marked is at rest: its recompute answers at
// once (dil::Wake). Written into by its holder, it wakes, and what it works
// out from that is read in the same frame.
DIL_TEST(Placement, held_component_rests_and_wakes)
{
    Screen<ui::PlacementTest> s(opts());
    s.frames(3);
    const unsigned long long before = dil::flush_skips();
    s.frame();
    EXPECT2(dil::flush_skips() > before,
            "an idle frame: the queuer's recompute skipped (" + std::to_string(dil::flush_skips() - before) +
                " skips)");
    const dil::Text* shown = static_cast<const dil::Text*>(kids(&s.root())[3]);
    s->set_boost(3);
    s.frame();
    same(shown->text, "v0 d6", "written into while at rest: woken, and worked out in that frame");
    s->set_boost(4);
    s.frame();
    same(shown->text, "v0 d8", "and again");
}
