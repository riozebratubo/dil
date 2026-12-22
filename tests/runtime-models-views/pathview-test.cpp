// Drives v9 stage 5's PathView test screen, tests\runtime-models-views\pathview-test.dil,
// frame by frame.
//
//   tests\runtime-models-views\screen-test.ps1 -Name pathview-test
//
// No window and no GL. Scale is 1, so a dp is a px. Frames are 16 ms apart.
#include "pathview-test.dil.h"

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

void near(float got, float want, const std::string& what, float tol = 0.5f)
{
    check(fabsf(got - want) <= tol, what + " (got " + std::to_string(got) + ", want " + std::to_string(want) + ")");
}

const float kDt   = 0.016f;
double      g_now = 0.0;

template <class C>
void frame(C& s)
{
    g_now += kDt;
    dil::set_frame_time(kDt, g_now);
    dil::Frame f = dil::begin_region(dil::Rect{ 0.0f, 0.0f, 600.0f, 1000.0f }, 1.0f);
    s.build(f.ctx);
    dil::end(f);
}

template <class C>
void frames(C& s, int n)
{
    for (int i = 0; i < n; ++i)
        frame(s);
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
void tap_at(C& s, float x, float y)
{
    dil::input::press(1, x, y, g_now);
    frame(s);
    dil::input::release(1, x, y, g_now);
    frame(s);
    frame(s);
}

template <class C>
void tap(C& s, dil::Item* it)
{
    tap_at(s, it->frame.x + 1.0f, it->frame.y + it->frame.h * 0.5f);
}

float centre_x(const dil::Item* it)
{
    return it ? it->frame.x + it->frame.w * 0.5f : -1000.0f;
}

void carousel()
{
    ui::PathViewTest s;
    frame(s);
    frame(s);
    dil::PathView* v       = static_cast<dil::PathView*>(child(s, 1));
    dil::Item*     buttons = child(s, 3);

    same(std::to_string(v->rows), "6", "six cards");
    same(std::to_string(v->live_count()), "5", "pathItemCount: five copies");
    same(tree(child(s, 2)), "0/6", "currentIndex and count");
    const float top = v->frame.y;

    // Row 0 in the middle, the rest half a path's fifth apart; row 3 is off it.
    near(centre_x(v->item_at_index(0)), 300.0f, "the current row in the middle");
    near(centre_x(v->item_at_index(1)), 420.0f, "row 1 after it");
    near(centre_x(v->item_at_index(5)), 180.0f, "row 5 before it");
    near(centre_x(v->item_at_index(4)), 60.0f, "row 4 first");
    check(v->item_at_index(3) == nullptr, "row 3 off the path");
    near(v->item_at_index(0)->frame.y + 40.0f, top + 100.0f, "centred on the path");

    // The attributes, as bindings: scale 1 in the middle, less either side; z too.
    near(v->item_at_index(0)->scale, 1.0f, "itemScale in the middle", 0.001f);
    near(v->item_at_index(1)->scale, 0.8f, "itemScale on its way down", 0.001f);
    near(v->item_at_index(4)->scale, 0.6f, "itemScale near the start", 0.001f);
    near(v->item_at_index(0)->z, 10.0f, "itemZ in the middle", 0.001f);
    same(tree(v->item_at_index(0)), "[a*]", "PathView.isCurrentItem");
    same(tree(v->item_at_index(1)), "[b]", "and not for the others");

    // The highlight at the range's start, under the rows.
    check(v->highlight != nullptr, "a highlight");
    near(centre_x(v->highlight), 300.0f, "the highlight in the middle");
    near(v->highlight->frame.w, 70.0f, "at its own size");

    // Next: eased, and the attributes follow every frame of it.
    tap(s, kids(buttons)[0]);
    frame(s);
    const float between = v->item_at_index(1)->scale;
    check(between > 0.8f && between < 1.0f, "row 1 growing on its way: " + std::to_string(between));
    frames(s, 30);
    same(tree(child(s, 2)), "1/6", "row 1 current");
    near(centre_x(v->item_at_index(1)), 300.0f, "row 1 in the middle");
    near(v->item_at_index(1)->scale, 1.0f, "and full size", 0.001f);
    same(tree(v->item_at_index(1)), "[b*]", "and marked");
    same(tree(v->item_at_index(0)), "[a]", "row 0 not");

    tap(s, kids(buttons)[1]);
    frames(s, 30);
    same(tree(child(s, 2)), "0/6", "previous: row 0");

    // Round the end, by currentIndex.
    tap(s, kids(buttons)[2]);
    frames(s, 30);
    same(tree(child(s, 2)), "4/6", "currentIndex = 4");
    near(centre_x(v->item_at_index(4)), 300.0f, "row 4 in the middle");
    check(v->item_at_index(1) == nullptr, "row 1 went off the path");

    // A tap on a row is the row's.
    const dil::Item* five = v->item_at_index(5);
    tap_at(s, centre_x(five), five->frame.y + five->frame.h * 0.5f);
    same(tree(child(s, 0)), "tapped f at 5, 6 cards", "a tap on a copy runs its handler");
    same(tree(child(s, 2)), "5/6", "which makes it current");
    frames(s, 30);
    same(tree(child(s, 2)), "5/6", "and the view's own release does not put it back");
    near(centre_x(v->item_at_index(5)), 300.0f, "row 5 came to the middle");
    tap(s, kids(buttons)[2]);
    frames(s, 30);
    same(tree(child(s, 2)), "4/6", "row 4 again");

    tap(s, kids(buttons)[4]);
    same(tree(child(s, 0)), "middle 4", "indexAt");

    // A card appended after the current one: the current row stays in the middle.
    tap(s, kids(buttons)[3]);
    frames(s, 5);
    same(tree(child(s, 2)), "4/7", "seven cards, row 4 still current");
    near(centre_x(v->item_at_index(4)), 300.0f, "still in the middle");

    tap(s, kids(buttons)[5]);
    frames(s, 2);
    same(tree(child(s, 2)), "2/7", "positionViewAtIndex(2, Center)");
    near(centre_x(v->item_at_index(2)), 300.0f, "row 2 in the middle");
}

void dial()
{
    ui::PathViewTest s;
    frame(s);
    frame(s);
    dil::PathView* d = static_cast<dil::PathView*>(child(s, 4));
    same(std::to_string(d->rows), "4", "a for block's four rows");
    check(d->path_closed(), "a closed square");
    const float x0 = d->frame.x, y0 = d->frame.y;
    // No range: row 0 where the path starts, the rest a side apart.
    near(centre_x(d->item_at_index(0)), x0 + 10.0f, "row 0 at the start");
    near(centre_x(d->item_at_index(1)), x0 + 110.0f, "row 1 at the first corner");
    const dil::Item* two = d->item_at_index(2);
    near(two->frame.y + two->frame.h * 0.5f, y0 + 110.0f, "row 2 at the second");
    same(tree(d->item_at_index(3)), "3+", "PathView.onPath in a for block");
}

} // namespace

int main()
{
    carousel();
    dial();
    printf("\n%d of %d checks passed\n", checks - failures, checks);
    return failures ? 1 : 0;
}
