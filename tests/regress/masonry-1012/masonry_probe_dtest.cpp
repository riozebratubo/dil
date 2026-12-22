// MasonryView: cards go under the shortest column, at the
// column's width; a new column count re-places them; nearing the end runs
// onEndReached, again only once rows were added or the end left reach; the
// rows above stay where they were when the view scrolls back over them.
//
//   .\tests\regress\masonry-1012\masonry-dtest.ps1
#include "masonry-probe.dil.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <math.h>

#include <string>
#include <vector>

using dil::test::Screen;

namespace {

const float kW = 400.0f, kH = 500.0f, kGap = 10.0f, kHeader = 40.0f;

dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = kW;
    o.height = kH;
    o.scale  = 1.0f;
    return o;
}

struct Place
{
    float x, y, w, h;
};

// The placement worked out again, independently: shortest column first, the
// leftmost of equals, starting under the header.
std::vector<Place> expected(int n, int cols)
{
    const float        colw = (kW - kGap * (float)(cols - 1)) / (float)cols;
    std::vector<float> ends((size_t)cols, kHeader);
    std::vector<Place> out;
    for (int i = 0; i < n; ++i)
    {
        int best = 0;
        for (int k = 1; k < cols; ++k)
            if (ends[(size_t)k] < ends[(size_t)best])
                best = k;
        const float h = 40.0f + (float)(i % 5) * 30.0f;
        out.push_back(Place{ (float)best * (colw + kGap), ends[(size_t)best], colw, h });
        ends[(size_t)best] += h + kGap;
    }
    return out;
}

float content_end(int n, int cols)
{
    const std::vector<Place> p = expected(n, cols);
    float end = kHeader;
    for (const Place& q : p)
        end = std::max(end, q.y + q.h);
    return end;
}

// Every card that has a copy is where the placement says, as wide as its
// column. Returns how many were checked.
template <class S>
int check_cards(S& s, int n, int cols, const char* what)
{
    dil::ListView*           mv = s.find("#mv").template as<dil::ListView>();
    const std::vector<Place> p  = expected(n, cols);
    int                      seen = 0;
    for (int i = 0; i < n; ++i)
    {
        const auto hits = s.find_all("name:'card" + std::to_string(i) + "'");
        if (hits.empty())
            continue;
        ++seen;
        const dil::Rect r = hits.front().rect();
        const Place&    q = p[(size_t)i];
        const float     y = q.y - mv->content_y();
        EXPECT2(fabsf(r.x - q.x) < 0.5f && fabsf(r.y - y) < 0.5f && fabsf(r.w - q.w) < 0.5f &&
                    fabsf(r.h - q.h) < 0.5f,
                std::string(what) + ": card" + std::to_string(i) + " at " + std::to_string(r.x) + "," +
                    std::to_string(r.y) + " " + std::to_string(r.w) + "x" + std::to_string(r.h) +
                    ", wanted " + std::to_string(q.x) + "," + std::to_string(y) + " " +
                    std::to_string(q.w) + "x" + std::to_string(q.h));
    }
    return seen;
}

} // namespace

DIL_TEST(Masonry, two_columns_shortest_first)
{
    Screen<ui::MasonryProbe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const int seen = check_cards(s, 30, 2, "2 columns");
    EXPECT2(seen >= 8, "the first screenful has copies (" + std::to_string(seen) + ")");
    EXPECT2(s.find_all("name:'card29'").empty(), "the last card, far below, has none");
    EXPECT2(s->loads() == 0, "the end is out of reach, so nothing was loaded (" +
                                 std::to_string(s->loads()) + ")");
    dil::ListView* mv = s.find("#mv").as<dil::ListView>();
    EXPECT2(fabsf(mv->content_size().h - content_end(30, 2)) < 0.5f,
            "the content is as tall as the tallest column (" + std::to_string(mv->content_size().h) +
                " vs " + std::to_string(content_end(30, 2)) + ")");
}

DIL_TEST(Masonry, column_count_replaces)
{
    Screen<ui::MasonryProbe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    for (int cols : { 3, 4, 1, 2 })
    {
        s->set_cols(cols);
        s.frame();   // a write from C++ asks for no frame of its own
        EXPECT2(s.settle(), "settles at " + std::to_string(cols) + " columns");
        const std::string what = std::to_string(cols) + " columns";
        dil::MasonryView* mv   = s.find("#mv").as<dil::MasonryView>();
        const float       colw = (kW - kGap * (float)(cols - 1)) / (float)cols;
        EXPECT2(mv && mv->columns == cols && fabsf(mv->column_width() - colw) < 0.5f,
                what + ": the view has " + std::to_string(mv ? mv->columns : -1) + " columns " +
                    std::to_string(mv ? mv->column_width() : -1.0f) + " px wide");
        EXPECT2(check_cards(s, 30, cols, what.c_str()) > 0, what + ": some cards show");
    }
}

DIL_TEST(Masonry, end_reached_loads_until_nothing_more)
{
    Screen<ui::MasonryProbe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    dil::ListView* mv = s.find("#mv").as<dil::ListView>();

    mv->set_content_y(mv->max_y());
    EXPECT2(s.settle(), "settles at the end");
    EXPECT2(s->loads() == 1 && s->count() == 60,
            "one load at the end (loads " + std::to_string(s->loads()) + ", count " +
                std::to_string(s->count()) + ")");

    mv->set_content_y(mv->max_y());
    EXPECT2(s.settle(), "settles at the new end");
    EXPECT2(s->loads() == 2 && s->count() == 90, "a second load (loads " + std::to_string(s->loads()) +
                                                     ", count " + std::to_string(s->count()) + ")");

    mv->set_content_y(mv->max_y());
    EXPECT2(s.settle(), "settles at the last end");
    EXPECT2(s->loads() == 3 && s->count() == 90,
            "a third run, which adds nothing (loads " + std::to_string(s->loads()) + ")");

    // Sitting at the end with nothing more: no run per frame.
    s.frames(30);
    mv->set_content_y(mv->max_y() - 1.0f);
    EXPECT2(s.settle(), "settles");
    EXPECT2(s->loads() == 3, "no more runs while nothing changes (loads " + std::to_string(s->loads()) + ")");

    // Out of reach and back: one more.
    mv->set_content_y(0.0f);
    EXPECT2(s.settle(), "settles at the top");
    mv->set_content_y(mv->max_y());
    EXPECT2(s.settle(), "settles at the end again");
    EXPECT2(s->loads() == 4, "the end came back into reach (loads " + std::to_string(s->loads()) + ")");

    // And everything placed as the algorithm says, back at the top.
    mv->set_content_y(0.0f);
    EXPECT2(s.settle(), "settles at the top");
    check_cards(s, 90, 2, "back at the top");
    EXPECT2(fabsf(mv->content_size().h - content_end(90, 2)) < 0.5f,
            "the content is as tall as the tallest column (" + std::to_string(mv->content_size().h) +
                " vs " + std::to_string(content_end(90, 2)) + ")");
}

DIL_TEST(Masonry, middle_is_exact_after_a_jump)
{
    // Jumping into the middle before anything above was seen: the rows above
    // are measured first, so what shows is where the full placement puts it.
    Screen<ui::MasonryProbe> s(opts());
    s->set_cap(30);
    EXPECT2(s.settle(), "the screen settles");
    dil::ListView* mv = s.find("#mv").as<dil::ListView>();
    mv->set_content_y(900.0f);
    EXPECT2(s.settle(), "settles in the middle");
    EXPECT2(check_cards(s, 30, 2, "middle") > 0, "cards show in the middle");
}

DIL_TEST(Masonry, index_at)
{
    Screen<ui::MasonryProbe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    dil::ListView*           mv = s.find("#mv").as<dil::ListView>();
    const std::vector<Place> p  = expected(30, 2);
    for (int i = 0; i < 8; ++i)
    {
        const Place& q = p[(size_t)i];
        const int    r = mv->index_at(q.x + q.w * 0.5f, q.y + q.h * 0.5f);
        EXPECT2(r == i, "index_at the middle of card" + std::to_string(i) + " says " + std::to_string(r));
    }
    // The gap between the columns, and the header.
    EXPECT2(mv->index_at(p[0].w + kGap * 0.5f, 100.0f) == -1, "the column gap is no card");
    EXPECT2(mv->index_at(20.0f, 20.0f) == -1, "the header is no card");
}

DIL_TEST(Masonry, tap_is_a_click_not_a_hold)
{
    // An app 2026-10-12: a tap on a card opened its long-press menu in the preview.
    Screen<ui::MasonryProbe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    s.tap("name:'card3'");
    s.advance(1000);
    EXPECT2(s->clicks() == 1 && s->holds() == 0 && s->lastClicked() == 3,
            "a tap clicks card3 (clicks " + std::to_string(s->clicks()) + ", holds " + std::to_string(s->holds()) +
                ", last " + std::to_string(s->lastClicked()) + ")");
    s.idle(3000);
    s.frame();
    s.tap("name:'card1'");
    s.advance(1000);
    EXPECT2(s->clicks() == 2 && s->holds() == 0 && s->lastClicked() == 1,
            "after an idle while, still a click (clicks " + std::to_string(s->clicks()) + ", holds " +
                std::to_string(s->holds()) + ")");
}
