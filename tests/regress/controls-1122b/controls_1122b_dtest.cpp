// Controls review 28 (2026-11-22): the fixes, one suite each.
//
//   .\tests\regress\dtest-run.ps1 -Dir controls-1122b -Dil controls-1122b-probe.dil -Cpp controls_1122b_dtest.cpp [-Style x]
#include "controls-1122b-probe.dil.h"

#include "dil/runtime/dil_keycodes.h"
#include "dil/runtime/dil_navigator.h"
#include "dil/runtime/dil_view.h"
#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <math.h>
#include <stdio.h>

#include <chrono>
#include <string>
#include <vector>

using dil::test::Screen;
namespace K = dil::keys;
using P = ui::Controls1122bProbe;
using S = Screen<P>;

namespace {

dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 600.0f;
    o.height = 600.0f;
    o.scale  = 1.0f;   // px == dp
    return o;
}

dil::ListView* list_of(S& s)
{
    if (const std::vector<dil::Item*>* k = s.root().child_list())
        for (dil::Item* it : *k)
            if (dil::ListView* v = dynamic_cast<dil::ListView*>(it))
                if (!dynamic_cast<dil::GridView*>(v))
                    return v;
    return nullptr;
}

// What the probe's delegate is: 20.3 + (index % 7) * 3.1, as a real, in px.
float h_of(int i)
{
    return (float)(20.3 + (double)(i % 7) * 3.1);
}

const float kSpacing = 1.5f;

} // namespace

//-----------------------------------------------------------------------------
// #1 SwipeView: a sideways wheel turns whole pages
//-----------------------------------------------------------------------------

DIL_TEST(R28Swipe, sideways_wheel_turns_whole_pages)
{
    S s(opts());
    s.advance(300);
    EXPECT_COMPARE((int)s->swipeIndex(), 0);

    s.wheel(150, 50, 1.0f, 0.0f);
    s.advance(800);
    EXPECT_COMPARE((int)s->swipeIndex(), 1);
    EXPECT_NEAR((float)s->swipePos(), 1.0f, 0.001f);

    // A touchpad's parts of a notch: a page once they make a whole one.
    s.wheel(150, 50, 0.4f, 0.0f);
    s.wheel(150, 50, 0.4f, 0.0f);
    s.advance(400);
    EXPECT_COMPARE((int)s->swipeIndex(), 1);
    EXPECT_NEAR((float)s->swipePos(), 1.0f, 0.001f);
    s.wheel(150, 50, 0.4f, 0.0f);
    s.advance(800);
    EXPECT_COMPARE((int)s->swipeIndex(), 2);
    EXPECT_NEAR((float)s->swipePos(), 2.0f, 0.001f);

    // Past the last page: it stays.
    s.wheel(150, 50, 1.0f, 0.0f);
    s.advance(800);
    EXPECT_COMPARE((int)s->swipeIndex(), 2);
    EXPECT_NEAR((float)s->swipePos(), 2.0f, 0.001f);

    // Back the other way.
    s.wheel(150, 50, -1.0f, 0.0f);
    s.advance(800);
    EXPECT_COMPARE((int)s->swipeIndex(), 1);
    EXPECT_NEAR((float)s->swipePos(), 1.0f, 0.001f);
}

DIL_TEST(R28Swipe, plain_wheel_on_a_horizontal_view_moves_nothing)
{
    S s(opts());
    s.advance(300);
    s.wheel(150, 50, 0.0f, -1.0f);
    s.wheel(150, 50, 0.0f, 1.0f);
    s.advance(800);
    EXPECT_COMPARE((int)s->swipeIndex(), 0);
    EXPECT_NEAR((float)s->swipePos(), 0.0f, 0.001f);
}

//-----------------------------------------------------------------------------
// #3 GridView: wrapping goes to the first or the last cell
//-----------------------------------------------------------------------------

DIL_TEST(R28Grid, wrap_goes_to_first_or_last_cell)
{
    S s(opts());
    s.advance(300);
    struct Step { int from; int key; int to; };
    const Step steps[] = {
        { 8, K::Key_Down, 0 },   // the remainder said 1
        { 7, K::Key_Down, 0 },
        { 6, K::Key_Down, 9 },   // a cell below: no wrap
        { 2, K::Key_Up, 9 },     // the remainder said 9 too, from -1
        { 1, K::Key_Up, 9 },     // the remainder said 8
        { 9, K::Key_Up, 6 },
    };
    for (const Step& st : steps)
    {
        s.call_with([&](P& x, const dil::Ctx& c) { x.fn_gridTo(c, st.from); });
        s.frames(2);
        EXPECT_COMPARE((int)s->gridIndex(), st.from);
        s.key(st.key);
        s.frames(2);
        EXPECT_COMPARE((int)s->gridIndex(), st.to);
    }
}

//-----------------------------------------------------------------------------
// #4 ListView: the starts worked out from the trees
//-----------------------------------------------------------------------------

namespace {

// The live rows: contiguous (each starts where the one before ends, plus the
// spacing), each placed where its start says, and index_at finds each.
void check_live_rows(dil::ListView& v, int rows, int& seen)
{
    seen       = 0;
    int   prev = -1;
    float prev_y = 0.0f;
    for (int r = 0; r < rows; ++r)
    {
        dil::Item* it = v.item_at_index(r);
        if (!it)
            continue;
        ++seen;
        EXPECT_NEAR(v.row_size(r), h_of(r), 0.001f);
        if (prev == r - 1 && prev >= 0)
        {
            EXPECT_NEAR(v.row_start(r) - v.row_start(prev), h_of(prev) + kSpacing, 0.02f);
            EXPECT_NEAR(it->frame.y - prev_y, h_of(prev) + kSpacing, 0.02f);
        }
        const float mid = v.row_start(r) + h_of(r) * 0.5f;
        EXPECT_COMPARE(v.index_at(5.0f, mid), r);
        prev   = r;
        prev_y = it->frame.y;
    }
}

} // namespace

DIL_TEST(R28List, jump_far_rows_contiguous_on_a_whole_pixel)
{
    S s(opts());
    s.advance(300);
    dil::ListView* v = list_of(s);
    EXPECT(v != nullptr);
    if (!v)
        return;
    const int rows = 3000;

    s.call_with([&](P& x, const dil::Ctx& c) { x.fn_listAt(c, 2000); });
    s.frames(4);
    int seen = 0;
    check_live_rows(*v, rows, seen);
    EXPECT_GT(seen, 5);
    // The run that starts after the rows only counted starts on a whole pixel.
    int first = -1;
    for (int r = 1; r < rows && first < 0; ++r)
        if (v->item_at_index(r) && !v->item_at_index(r - 1))
            first = r;
    EXPECT(first > 0);
    if (first > 0)
        EXPECT_NEAR(v->row_start(first), roundf(v->row_start(first)), 0.001f);
    // The row asked for is at the top.
    EXPECT_NEAR((float)s->listContentY(), v->row_start(2000), 0.01f);
}

DIL_TEST(R28List, scrolled_through_every_start_is_the_sum)
{
    S s(opts());
    s.advance(300);
    dil::ListView* v = list_of(s);
    EXPECT(v != nullptr);
    if (!v)
        return;
    const int rows = 3000;
    // Down the whole list a viewport at a time, so every row is measured.
    for (float y = 0.0f; y < 3000.0f * 32.0f; y += 250.0f)
    {
        s.call_with([&](P& x, const dil::Ctx& c) { x.fn_listY(c, y); });
        s.frames(2);
        int seen = 0;
        check_live_rows(*v, rows, seen);
    }
    double at = 0.0;
    float  worst = 0.0f;
    for (int r = 0; r < rows; ++r)
    {
        worst = fmaxf(worst, fabsf(v->row_start(r) - (float)at));
        at += (double)h_of(r) + kSpacing;
    }
    EXPECT_LT(worst, 0.1f);
    EXPECT_NEAR(v->row_start(rows), (float)(at - kSpacing), 0.1f);
}

// Not a pass/fail test: how long scrolling a long list of rows of many
// heights takes, for an A/B against the old summing (tools/review-1122b-mutation).
DIL_TEST(R28List, scroll_cost_200k_rows)
{
    S s(opts());
    s.call_with([&](P& x, const dil::Ctx&) { x.set_rowCount(200000); });
    s.advance(300);
    const auto t0 = std::chrono::steady_clock::now();
    for (int i = 1; i <= 400; ++i)
    {
        s.call_with([&](P& x, const dil::Ctx& c) { x.fn_listY(c, (float)i * 40.0f); });
        s.frame();
    }
    const double ms =
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    printf("R28List scroll_cost_200k_rows: 400 frames in %.1f ms (%.3f ms a frame)\n", ms, ms / 400.0);
    EXPECT_GT((float)s->listContentY(), 1000.0f);
}

//-----------------------------------------------------------------------------
// #5 TextMetrics: case and letter spacing
//-----------------------------------------------------------------------------

DIL_TEST(R28Metrics, case_and_spacing_are_measured)
{
    S s(opts());
    s.advance(300);
    EXPECT_GT((float)s->plainWide(), 1.0f);
    EXPECT_NEAR((float)s->upperWide(), (float)s->plainWide(), 0.01f);
    // "straße" upper-cased is "STRASSE", a letter longer: measured as shown.
    EXPECT_LT((float)s->casedWide(), (float)s->plainWide() - 1.0f);
    // After every character, as Text's: seven of 2.
    EXPECT_NEAR((float)s->spacedWide(), (float)s->plainWide() + 14.0f, 0.05f);
}

//-----------------------------------------------------------------------------
// #6, #7 Navigator links and numbers
//-----------------------------------------------------------------------------

DIL_TEST(R28Nav, link_path_is_case_sensitive)
{
    const char* const pre[] = { "https://Example.com/App", "myapp:" };
    std::string rest;
    EXPECT(dil::nav_strip_link("HTTPS://example.COM/App/book/1", pre, 2, rest));
    EXPECT_COMPARE(rest, std::string("book/1"));
    // Another path: not this app's link (and a scheme, so not a bare path).
    EXPECT(!dil::nav_strip_link("https://example.com/app/book/1", pre, 2, rest));
    // A scheme is case-blind throughout.
    EXPECT(dil::nav_strip_link("MYAPP://book/2", pre, 2, rest));
    EXPECT_COMPARE(rest, std::string("book/2"));
}

DIL_TEST(R28Nav, int_takes_a_plus_sign)
{
    int v = 0;
    EXPECT(dil::nav_parse(std::string("+5"), v));
    EXPECT_COMPARE(v, 5);
    EXPECT(dil::nav_parse(std::string("-7"), v));
    EXPECT_COMPARE(v, -7);
    EXPECT(!dil::nav_parse(std::string("+"), v));
    EXPECT(!dil::nav_parse(std::string("++5"), v));
    EXPECT(!dil::nav_parse(std::string("+-5"), v));
    EXPECT(dil::nav_parse(std::string("+2147483647"), v));
    EXPECT_COMPARE(v, 2147483647);
}
