// fix rep (2026-10-20): what the rep fixes do at run time, on rep_screen.dil --
// handlers in copies run, rows change, parked copies stop listening.
//
//   pwsh -File tests/regress/compiler-1019/rep/fix/dtest/rep-dtest.ps1
#include "rep_screen.dil.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <cstdio>
#include <string>

using dil::test::Screen;

namespace {

dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 300.0f;
    o.height = 900.0f;
    o.scale  = 1.0f;
    return o;
}

std::string n(int v) { return std::to_string(v); }

} // namespace

// E2-1 / I5: the component's inline handler and every copy's Connections.
DIL_TEST(RepConnections, outer_instance_fan)
{
    Screen<ui::RepScreen> s(opts());
    s.frames(3);
    s.call(&ui::RepScreen::fn_ringOuter);
    EXPECT2(s->heardByRoot() == 1, "the inline handler ran once (" + n(s->heardByRoot()) + ")");
    EXPECT2(s->heardByCopies() == 3, "each of the 3 copies heard it (" + n(s->heardByCopies()) + ")");
}

DIL_TEST(RepConnections, inner_instance_and_global)
{
    Screen<ui::RepScreen> s(opts());
    s.frames(3);
    s.call(&ui::RepScreen::fn_tickBus);
    EXPECT2(s->heardGlobal() == 3, "each copy heard the global (" + n(s->heardGlobal()) + ")");
    s.call(&ui::RepScreen::fn_ringInners);   // each copy starts its Timer, which rings its own bell
    s.advance(200);
    EXPECT2(s->heardInner() == 3, "each copy heard its own instance (" + n(s->heardInner()) + ")");
}

// E2-4 / E2-1: a reusing view parks copies on a scroll; parked ones hear
// nothing and their Timers keep running without a dangling frame.
DIL_TEST(RepConnections, parked_copies_unlink)
{
    Screen<ui::RepScreen> s(opts());
    s.frames(3);
    s.call(&ui::RepScreen::fn_pokeView);
    const int before = s->poked();
    EXPECT2(before > 0 && before < 12, "only the copies the view made heard it (" + n(before) + ")");
    s.call(&ui::RepScreen::fn_scrollFar);
    s.advance(200);
    const int runs = s->timerRuns();
    EXPECT2(runs > 0, "the copies' Timers ran (" + n(runs) + ")");
    s.call(&ui::RepScreen::fn_pokeView);
    const int after = s->poked() - before;
    std::printf("      parked_copies_unlink: %d copies heard before the scroll, %d after; %d timer runs\n",
                before, after, runs);
    EXPECT2(after > 0 && after <= before + 1,
            "after the scroll, the live copies heard it once each, parked ones not (" + n(after) +
                " vs " + n(before) + " before)");

    // Three rows showing, then two: the third copy is parked, and must not
    // hear the next ring (a parked copy unlinks in dil_pooled_).
    s.call(&ui::RepScreen::fn_scrollTop);
    s.frames(3);
    s.call(&ui::RepScreen::fn_scrollHalf);
    s.frames(3);
    int at = s->poked();
    s.call(&ui::RepScreen::fn_pokeView);
    const int three = s->poked() - at;
    s.call(&ui::RepScreen::fn_scrollTop);
    s.frames(3);
    at = s->poked();
    s.call(&ui::RepScreen::fn_pokeView);
    const int two = s->poked() - at;
    std::printf("      parked_copies_unlink: %d heard with three rows showing, %d with two\n", three, two);
    EXPECT2(three == 3, "three rows showing, three heard (" + n(three) + ")");
    EXPECT2(two == 2, "two rows showing, the parked third did not hear (" + n(two) + ")");
}

// Row write-back: model.done = v over a list and a ListModel, and nested
// blocks (groups[i].items[j].done), plus a delegate's own list appended to.
DIL_TEST(RepRows, written_back)
{
    Screen<ui::RepScreen> s(opts());
    s.frames(3);
    EXPECT2(s->fn_todosDone() == 0 && s->fn_groupsDone() == 0 && s->fn_lmDone() == 0, "nothing done yet");
    s.call(&ui::RepScreen::fn_writeRows);
    s.advance(200);
    EXPECT2(s->fn_todosDone() == 2, "model.done = true wrote both list rows (" + n(s->fn_todosDone()) + ")");
    EXPECT2(s->fn_groupsDone() == 3, "row.done = true wrote every nested row (" + n(s->fn_groupsDone()) + ")");
    EXPECT2(s->fn_lmDone() == 2, "model.done = true wrote both ListModel rows (" + n(s->fn_lmDone()) + ")");
    EXPECT2(s->written() == 3, "each nested copy appended to its own tags once (" + n(s->written()) + ")");
    EXPECT2(s->fn_globalDone() == 2, "t.done = true wrote both rows of the global's list (" +
                                         n(s->fn_globalDone()) + ")");
    EXPECT2(s->fn_lmTags() == 5, "model.tags.append(7) grew both ListModel rows' lists, 3 -> 5 (" +
                                     n(s->fn_lmTags()) + ")");
}

// A component instance inside a parked copy, listening to a global: silent
// while parked (dil_park_), hears again once reused (dil_unpark_).
DIL_TEST(RepConnections, instance_in_parked)
{
    Screen<ui::RepScreen> s(opts());
    s.frames(3);
    s.call(&ui::RepScreen::fn_instHalf);   // three rows: three listeners
    s.frames(3);
    int at = s->tally();
    s.call(&ui::RepScreen::fn_pingAll);
    const int three = s->tally() - at;
    s.call(&ui::RepScreen::fn_instTop);    // two rows: the third's listener parked
    s.frames(3);
    at = s->tally();
    s.call(&ui::RepScreen::fn_pingAll);
    const int two = s->tally() - at;
    s.call(&ui::RepScreen::fn_instHalf);   // reused: unparked
    s.frames(3);
    at = s->tally();
    s.call(&ui::RepScreen::fn_pingAll);
    const int again = s->tally() - at;
    std::printf("      instance_in_parked: %d, then %d parked, then %d reused\n", three, two, again);
    EXPECT2(three == 3, "three rows, three instances heard (" + n(three) + ")");
    EXPECT2(two == 2, "the parked row's instance did not hear (" + n(two) + ")");
    EXPECT2(again == 3, "reused, it hears again (" + n(again) + ")");
}

// The copies of a block inside a parked copy unlink too, and relink on reuse.
DIL_TEST(RepConnections, nested_in_parked)
{
    Screen<ui::RepScreen> s(opts());
    s.frames(3);
    s.call(&ui::RepScreen::fn_nestHalf);   // three rows showing: 3 x 2 inner copies
    s.frames(3);
    int at = s->nestedPoked();
    s.call(&ui::RepScreen::fn_pokeNested);
    const int six = s->nestedPoked() - at;
    s.call(&ui::RepScreen::fn_nestTop);    // two rows: the third is parked with its two
    s.frames(3);
    at = s->nestedPoked();
    s.call(&ui::RepScreen::fn_pokeNested);
    const int four = s->nestedPoked() - at;
    s.call(&ui::RepScreen::fn_nestHalf);   // reused: relinked
    s.frames(3);
    at = s->nestedPoked();
    s.call(&ui::RepScreen::fn_pokeNested);
    const int again = s->nestedPoked() - at;
    std::printf("      nested_in_parked: %d, then %d parked, then %d reused\n", six, four, again);
    EXPECT2(six == 6, "three rows, six inner copies heard (" + n(six) + ")");
    EXPECT2(four == 4, "the parked row's two inner copies did not hear (" + n(four) + ")");
    EXPECT2(again == 6, "reused, they hear again (" + n(again) + ")");
}

// I7: Connections { target: root } at the component and in each copy -- the
// component's own signal and its property's change.
DIL_TEST(RepConnections, target_root)
{
    Screen<ui::RepScreen> s(opts());
    s.frames(3);
    s.call(&ui::RepScreen::fn_poke);
    EXPECT2(s->rootSeen() == 103, "the component's Connections and each of 3 copies heard poked (" +
                                      n(s->rootSeen()) + ")");
    EXPECT2(s->rootChanges() == 3, "each copy heard count change once (" + n(s->rootChanges()) + ")");
}

// I7: onNChanged on a delegate's property, onWidthChanged on a built-in in a
// delegate -- per copy, never for the first value.
DIL_TEST(RepWatches, per_copy)
{
    Screen<ui::RepScreen> s(opts());
    s.frames(3);
    EXPECT2(s->nChanges() == 0, "no change at the start (" + n(s->nChanges()) + ")");
    EXPECT2(s->widthChanges() == 0, "no width change at the start (" + n(s->widthChanges()) + ")");
    s.call(&ui::RepScreen::fn_bumpBase);
    EXPECT2(s->nChanges() == 2, "copies 1 and 2 saw n change, copy 0 (n = 0) not (" + n(s->nChanges()) + ")");
    s.call(&ui::RepScreen::fn_widen);
    EXPECT2(s->widthChanges() == 3, "each copy's Rectangle saw its width change (" + n(s->widthChanges()) + ")");
}
