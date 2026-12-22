// The dilc review of 2026-11-11, as the generated code runs it
// (dilc-1111-probe.dil): a property reading what a Column of `for` rows
// measures to follows the rows in the frame they change, what reads such a
// property follows it when a block makes copies, and removeAt's index is
// taken before the walk down to its list.
//
//   .\tests\lang-logic-types\dilc-1111-dtest.ps1
#include "dilc-1111-probe.dil.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <chrono>
#include <string>

using dil::test::Screen;

namespace {

dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 200.0f;
    o.height = 200.0f;
    o.scale  = 1.0f;
    return o;
}

} // namespace

DIL_TEST(Dilc1111, a_size_follows_the_rows_of_a_for)
{
    Screen<ui::Dilc1111Rows> s(opts());
    s.settle();
    DIL_EXPECT_COMPARE(s->total(), 2 + 3 + 4);
    DIL_EXPECT_COMPARE(s->ranged_total(), 2 * 11);

    // Each row's own height: nothing but the copies' bindings changes.
    s.call_with([](ui::Dilc1111Rows& p, const dil::Ctx& c) { p.fn_grow_rows(c); });
    s.settle();
    DIL_EXPECT_COMPARE(s->total(), 6 + 7 + 8);        // 9: one change behind
    DIL_EXPECT_COMPARE(s->ranged_total(), 2 * 15);

    // A row more, of a list and of a count.
    s.call_with([](ui::Dilc1111Rows& p, const dil::Ctx& c) { p.fn_add_row(c); });
    s.settle();
    DIL_EXPECT_COMPARE(s->total(), 6 + 7 + 8 + 9);
    s.call_with([](ui::Dilc1111Rows& p, const dil::Ctx& c) { p.fn_more(c); });
    s.settle();
    DIL_EXPECT_COMPARE(s->ranged_total(), 4 * 15);
}

DIL_TEST(Dilc1111, what_reads_a_size_property_follows_it)
{
    Screen<ui::Dilc1111Chain> s(opts());
    s.settle();
    DIL_EXPECT_COMPARE(s->tall(), 7);
    DIL_EXPECT_COMPARE(s->follows(), 107);
    DIL_EXPECT_COMPARE(s->twice(), 14);

    s.call_with([](ui::Dilc1111Chain& p, const dil::Ctx& c) { p.fn_swap(c); });
    s.settle();
    DIL_EXPECT_COMPARE(s->tall(), 7);
    DIL_EXPECT_COMPARE(s->follows(), 107);   // 102: left at what the new, unsized rows measured to
    DIL_EXPECT_COMPARE(s->twice(), 14);
}

DIL_TEST(Dilc1111, remove_at_takes_its_index_first)
{
    Screen<ui::Dilc1111Remove> s(opts());
    s.settle();
    int         calls = -1;
    std::string under;
    s.call_with([&](ui::Dilc1111Remove& p, const dil::Ctx& c) {
        calls = p.fn_out_of_range(c);
        under = p.fn_changed_under(c);
    });
    DIL_EXPECT_COMPARE(calls, 1);                       // 0: next() was never run
    DIL_EXPECT_COMPARE(under, std::string("40:2:2"));   // the old bag's freed list was written
}

DIL_TEST(Dilc1111, a_size_is_measured_again_after_the_copies_ran)
{
    Screen<ui::Dilc1111Later> s(opts());
    s.settle();
    DIL_EXPECT_COMPARE(s->across(), 2);
    s.call_with([](ui::Dilc1111Later& p, const dil::Ctx& c) { p.fn_widen(c); });
    s.settle();
    DIL_EXPECT_COMPARE(s->across(), 7);   // 2: measured before the `if` row had its width
}

DIL_TEST(Dilc1111, a_place_read_is_compared_with_what_was_read)
{
    Screen<ui::Dilc1111Place> s(opts());
    s.settle();
    DIL_EXPECT_COMPARE(s->at(), 10);
    s.call_with([](ui::Dilc1111Place& p, const dil::Ctx& c) { p.fn_bump(c); });
    s.settle();
    DIL_EXPECT_COMPARE(s->at(), 10);      // 50: the layout the instance was 50 wide in, for one pass
}

DIL_TEST(Dilc1111, min_max_abs_of_ints_and_whole_numbers_are_ints)
{
    Screen<ui::Dilc1111MinMax> s(opts());
    s.settle();
    DIL_EXPECT_COMPARE(s->fn_ranged(), 10 + 20 + 30 + 40);
    DIL_EXPECT_COMPARE(s->fn_picked(), 30);
    DIL_EXPECT_COMPARE(s->fn_bits(), (3 ^ 7) + (8 >> 1));
    DIL_EXPECT_COMPARE(s->fn_fraction(), std::string("2.5"));   // a real among them is still a real
}

DIL_TEST(Dilc1111, a_watcher_is_run_for_the_value_a_binding_settles_at)
{
    Screen<ui::Dilc1111Told> s(opts());
    s.settle();
    DIL_EXPECT_COMPARE(s->same(), std::string("100,"));
    DIL_EXPECT_COMPARE(s->tens(), std::string("100,"));
    for (int i = 0; i < 2; ++i)
    {
        s.call_with([](ui::Dilc1111Told& p, const dil::Ctx& c) { p.fn_step(c); });
        s.settle();
    }
    DIL_EXPECT_COMPARE(s->sum(), 100);
    DIL_EXPECT_COMPARE(s->same(), std::string("100,"));            // "100,102,100,102,100,": told of the value in between
    DIL_EXPECT_COMPARE(s->tens(), std::string("100,118,136,"));    // "100,120,118,138,136,"
}

DIL_TEST(Dilc1111, a_grouped_property_of_an_instance_is_written_through_its_id)
{
    Screen<ui::Dilc1111Grouped> s(opts());
    s.settle();
    DIL_EXPECT_COMPARE(s->lo(), 1.0);
    DIL_EXPECT_COMPARE(s->hi(), 9.0);
    s.call_with([](ui::Dilc1111Grouped& p, const dil::Ctx& c) { p.fn_narrow(c); });
    s.settle();
    DIL_EXPECT_COMPARE(s->lo(), 3.0);
    DIL_EXPECT_COMPARE(s->hi(), 7.0);
}

DIL_TEST(Dilc1111, the_base_state_prints_as_the_empty_string)
{
    using P = ui::Dilc1111StateName;
    Screen<P> s(opts());
    s.settle();
    DIL_EXPECT_COMPARE(s->shown(), std::string(""));     // "base"
    DIL_EXPECT_COMPARE(s->mood(), std::string("[]"));    // "[base]"
    DIL_EXPECT_COMPARE(s->atBase(), true);
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_light(c, true); });
    s.settle();
    DIL_EXPECT_COMPARE(s->shown(), std::string("lit"));
    DIL_EXPECT_COMPARE(s->atBase(), false);
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_light(c, false); });
    s->set_busy(true);
    s.settle();
    DIL_EXPECT_COMPARE(s->shown(), std::string(""));
    DIL_EXPECT_COMPARE(s->mood(), std::string("[loading]"));
}

// Review 2026-11-12. That this file compiles is most of it: dil::test builds
// the reflection, whose setter reads the property through a plain pointer.
DIL_TEST(Dilc1111, a_property_may_be_called_sync)
{
    using P = ui::Dilc1112Names;
    Screen<P> s(opts());
    s.settle();
    P& page = *s;
    DIL_EXPECT_COMPARE(page.sync(), true);          // did not compile: the private void sync()
    DIL_EXPECT_COMPARE(page.poll_scroll(), 3);
    DIL_EXPECT_COMPARE(s->both(), 13);
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_flip(c); });
    s.settle();
    DIL_EXPECT_COMPARE(page.sync(), false);
    DIL_EXPECT_COMPARE(s->both(), 4);

    Screen<ui::Dilc1112IdSync> t(opts());
    t.settle();
    DIL_EXPECT_COMPARE(t->w(), 30.0);
}

// Review 2026-11-12b. It did not compile: "'onQChanged' watches a property
// called 'q', and this component has none".
DIL_TEST(Dilc1111, a_property_of_an_element_inside_a_copy_is_watched)
{
    using P = ui::Dilc1112Nested;
    Screen<P> s(opts());
    s.settle();
    DIL_EXPECT_COMPARE(s->log(), std::string(""));           // a copy's first look is no change
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_put(c, 5); });
    s.settle();
    DIL_EXPECT_COMPARE(s->log(), std::string("r5 c50 r6 c51 "));
}

DIL_TEST(Dilc1111, a_watcher_past_an_instance_is_run_for_the_settled_value)
{
    using P = ui::Dilc1112Settle;
    Screen<P> s(opts());
    s.settle();
    // The instance's own handler says its first value, as a component's does;
    // the copies' first look is no change.
    DIL_EXPECT_COMPARE(s->log(), std::string("i101 "));      // "i1 i101 b1 b2 ": 0 * 100 + 1 on the way
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_clear(c); p.fn_put(c, 5); });
    s.settle();
    // No "i105" (the sibling's old 1 with the new 5), and no "d20": that copy
    // was made in this frame.
    DIL_EXPECT_COMPARE(s->log(), std::string("i505 b5 b6 "));
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_clear(c); p.fn_put(c, 7); });
    s.settle();
    DIL_EXPECT_COMPARE(s->log(), std::string("i707 d28 b7 b8 "));
}

// Review 2026-11-12c. "6 5 6" for good, the two values changing places every
// frame: the link was broken and the screen never came to rest.
DIL_TEST(Dilc1111, a_chain_of_links_changed_at_both_ends_settles)
{
    using P = ui::Dilc1112Chain;
    Screen<P> s(opts());
    s.settle();
    DIL_EXPECT_COMPARE(std::string(s->all()), std::string("1 1 1"));
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_ends(c); });
    s.frames(4);
    const std::string once = s->all();
    DIL_EXPECT(once == "6 6 6" || once == "5 5 5");           // one of the two written, in all three
    s.frames(1);
    DIL_EXPECT_COMPARE(std::string(s->all()), once);      // and it stays
    DIL_EXPECT(s.settle(200));                                // nothing left wanting a frame

    s.call_with([](P& p, const dil::Ctx& c) { p.fn_through_alias(c, 9); });
    s.settle();
    DIL_EXPECT_COMPARE(std::string(s->all()), std::string("9 9 9"));
    DIL_EXPECT_COMPARE(s->first(), 9);
}

// Review 2026-11-12c. Neither compiled.
DIL_TEST(Dilc1111, a_flickables_content_position_is_read_back)
{
    using P = ui::Dilc1112FlickPos;
    dil::test::ScreenOptions o = opts();
    o.scale = 2.0f;                                           // dp out, whatever the density
    Screen<P> s(o);
    s.settle();
    DIL_EXPECT_NEAR(s->pos(), 0.0, 0.01);
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_to(c, 40.0); });
    s.advance(100);
    DIL_EXPECT_NEAR(s->pos(), 40.0, 0.01);
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_press(c, true); });
    s.advance(100);
    DIL_EXPECT_NEAR(s->pos(), 120.0, 0.01);
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_press(c, false); });
    s.advance(100);
    DIL_EXPECT_NEAR(s->pos(), 40.0, 0.01);                   // back where the state found it
}

// Review 2026-11-13. None of the handlers in a block compiled ("'dilScope1'
// is inside a repeated block..."), nor did onTapsChanged anywhere.
DIL_TEST(Dilc1111, an_instances_item_handlers_work_inside_blocks)
{
    using P = ui::Dilc1113InBlocks;
    dil::test::ScreenOptions o = opts();
    o.width  = 200.0f;
    o.height = 400.0f;
    o.scale  = 1.0f;
    Screen<P> s(o);
    s.settle();
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_clear(c); });
    s.settle();
    // Focus through the copies of the `for`, each telling its own.
    s.key(dil::keys::Key_Tab);
    s.settle();
    DIL_EXPECT_COMPARE(s->log(), std::string("f01 "));
    s.key(dil::keys::Key_Tab);
    s.settle();
    DIL_EXPECT_COMPARE(s->log(), std::string("f01 f00 f11 "));
    // The copy of the `if`, told it is disabled.
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_clear(c); p.fn_off(c); });
    s.settle();
    DIL_EXPECT_COMPARE(s->log(), std::string("e0 "));
    // A property written on the instance, watched there: outside a block...
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_clear(c); });
    s.tap(95.0f, 140.0f);
    s.settle();
    DIL_EXPECT(s->log().find("t1 ") != std::string::npos);
    // ...and one per copy inside one.
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_clear(c); });
    s.tap(95.0f, 220.0f);
    s.settle();
    DIL_EXPECT(s->log().find("c11 ") != std::string::npos);
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_clear(c); });
    s.tap(95.0f, 180.0f);
    s.tap(95.0f, 180.0f);
    s.settle();
    DIL_EXPECT(s->log().find("c01 ") != std::string::npos);
    DIL_EXPECT(s->log().find("c02 ") != std::string::npos);
    // A delegate's, when Tab comes round to it.
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_clear(c); });
    for (int i = 0; i < 8 && s->log().find("d01 ") == std::string::npos; ++i)
    {
        s.key(dil::keys::Key_Tab);
        s.settle();
    }
    DIL_EXPECT(s->log().find("d01 ") != std::string::npos);
}

// #17: a property declared on a built-in element with signals of its own is
// watched there like any other element's.
DIL_TEST(Dilc1113, a_declared_property_is_watched_on_any_element)
{
    using P = ui::Dilc1113OwnWatch;
    dil::test::ScreenOptions o = opts();
    o.width  = 200.0f;
    o.height = 200.0f;
    o.scale  = 1.0f;
    Screen<P> s(o);
    s.settle();
    const int before = s->hits();
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_put(c, 5); });
    s.settle();
    // Six outside any block, two copies of the `for`, one of the `if`.
    DIL_EXPECT_COMPARE(s->hits() - before, 9);
    DIL_EXPECT(s->log().find("c5 ") != std::string::npos);
    DIL_EXPECT(s->log().find("m05 ") != std::string::npos);
    DIL_EXPECT(s->log().find("m16 ") != std::string::npos);

    using R = ui::Dilc1113OwnWatchRoot;
    o.width  = 100.0f;
    o.height = 100.0f;
    Screen<R> r(o);
    r.settle();
    r.tap(10.0f, 10.0f);
    r.settle();
    DIL_EXPECT_COMPARE(r->hits(), 1);
}

// #18: adding to a local string keeps what every form of it gives, and a loop
// that builds a long one costs what it adds.
DIL_TEST(Dilc1113, a_local_string_is_added_to_in_place)
{
    using P = ui::Dilc1113Append;
    dil::test::ScreenOptions o = opts();
    o.width  = 100.0f;
    o.height = 100.0f;
    o.scale  = 1.0f;
    Screen<P> s(o);
    s.settle();
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_forms(c); });
    DIL_EXPECT_COMPARE(s->out(), std::string("xyzxyz6xyzxyz6xyzxyz6!|<pqr1>|m1M"));

    // 150 000 pieces, about 2 MB: some 150 GB of copying before (minutes),
    // milliseconds now.
    const auto t0 = std::chrono::steady_clock::now();
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_build(c, 150000); });
    const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    DIL_EXPECT_COMPARE(s->big(), 1988890);
    DIL_EXPECT2(secs < 5.0, "building a long string in a loop took " + std::to_string(secs) + " s");
}

// #19: xs.insert(i, v).
DIL_TEST(Dilc1113, a_list_takes_a_value_at_an_index)
{
    using P = ui::Dilc1113Insert;
    dil::test::ScreenOptions o = opts();
    o.width  = 300.0f;
    o.height = 400.0f;
    o.scale  = 1.0f;
    Screen<P> s(o);
    s.settle();
    auto dump = [&]() {
        std::string d;
        s.call_with([&](P& p, const dil::Ctx&) { d = p.fn_dump(); });
        return d;
    };
    auto shows = [&](const char* text) { return s.find_all(std::string("text:'") + text + "'").size() == 1; };
    const int before = s->changes();

    s.call_with([](P& p, const dil::Ctx& c) { p.fn_put(c, 1, 15); });
    DIL_EXPECT_COMPARE(dump(), std::string("10,15,20,30"));
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_put(c, 0, 5); });
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_put(c, 5, 40); });   // at its length: appended
    DIL_EXPECT_COMPARE(dump(), std::string("5,10,15,20,30,40"));
    DIL_EXPECT_COMPARE(s->changes() - before, 3);
    // The rows a `for` and a ListView made, each where it belongs.
    for (const char* t : { "f0:5", "f1:10", "f2:15", "f5:40", "v0:5", "v2:15", "v3:20", "v5:40" })
        DIL_EXPECT2(shows(t), std::string("a row reads ") + t);

    // Past the end or before the start: said, and nothing changes.
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_put(c, 7, 1); });
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_put(c, -1, 1); });
    DIL_EXPECT_COMPARE(dump(), std::string("5,10,15,20,30,40"));
    DIL_EXPECT_COMPARE(s->changes() - before, 3);

    // Strings, bools, a list inside a struct, a local; index before value.
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_others(c); });
    DIL_EXPECT_COMPARE(s->out(), std::string("abc|tft|1,2,3|200,0,1,2,3"));
}
