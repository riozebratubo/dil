// Drives v8 stage 4's test screen, tests\runtime-anim-states\view-test.dil, frame by frame:
// a Row's add and move transitions with ViewTransition in their values, a
// binding reading a child while it moves, and an AnchorAnimation and a
// ParentAnimation through `via` in a reversible transition.
//
//   tests\runtime-anim-states\view-test.ps1
//
// No window. Scale is 1, so a dp is a px. Frames are 10 ms apart.
#include "view-test.dil.h"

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

void near(double got, double want, double tol, const std::string& what)
{
    char buf[64];
    snprintf(buf, sizeof(buf), " (got %.4f, want %.4f)", got, want);
    check(fabs(got - want) <= tol, what + buf);
}

const float kDt   = 0.010f;
double      g_now = 0.0;

void frame(ui::ViewTest& comp)
{
    g_now += kDt;
    dil::set_frame_time(kDt, g_now);
    dil::Frame f = dil::begin_region(dil::Rect{ 0.0f, 0.0f, 400.0f, 800.0f }, 1.0f);
    comp.build(f.ctx);
    dil::end(f);
}

void frames(ui::ViewTest& comp, int n)
{
    for (int i = 0; i < n; ++i)
        frame(comp);
}

// Down in one frame, up in the next: the tap lands in the second.
void tap(ui::ViewTest& comp, int n)
{
    const float x = 20.0f + 50.0f * (float)n;
    dil::input::press(1, x, 720.0f, g_now);
    frame(comp);
    dil::input::release(1, x, 720.0f, g_now);
    frame(comp);
}

double in_out_quad(double t) { return t < 0.5 ? 2 * t * t : 1 - pow(-2 * t + 2, 2) / 2; }
double in_cubic(double t)    { return t * t * t; }

void row_transitions()
{
    ui::ViewTest s;
    frames(s, 3);

    dil::Item& row = *(*s.root().child_list())[0];
    auto kid = [&](size_t i) { return (*row.child_list())[i]; };
    auto rx  = [&](size_t i) { return kid(i)->frame.x - row.frame.x; };

    check(row.child_list()->size() == 3, "two copies and `last`");
    near(rx(2), 100.0, 0.0, "no populate: `last` is where the row puts it");
    near(s.lastX(), 100.0, 0.0, "lastX reads it");

    // One more: the new copy is added at 100, `last` moves to 150.
    tap(s, 0);
    check(row.child_list()->size() == 4, "three copies now");
    near(rx(3), 100.0, 1e-4, "move: `last` starts where it was");
    near(rx(2), 0.0, 1e-4, "add: a new item waits at the row's corner until its pause ends");

    frames(s, 4);   // 40 ms: ViewTransition.index * 20 of pause is over
    near(rx(2), 200.0, 1e-3, "add: then x starts at ViewTransition.destination.x + 100");
    near(rx(3), 100.0 + 50.0 * in_out_quad(0.4), 1e-3, "move: 40 ms along InOutQuad");
    near(s.lastX(), rx(3), 1e-3, "a binding reading `last.x` follows it every frame");

    frames(s, 1);   // 50 ms
    near(rx(3), 125.0, 1e-3, "move: half way at 50 ms");
    near(s.lastX(), 125.0, 1e-3, "and lastX with it");
    near(rx(2), 190.0, 1e-3, "add: 10 ms into its slide");

    frames(s, 6);   // 110 ms: the move is over, the add has 30 ms to go
    near(rx(3), 150.0, 0.0, "move: arrived");
    near(rx(2), 200.0 - 100.0 * 0.7, 1e-3, "add: 70 ms into its slide");
    frames(s, 4);
    near(rx(2), 100.0, 0.0, "add: arrived");
    near(s.lastX(), 150.0, 0.0, "lastX settles on 150");

    // Nothing moves any more: the row is laid out only when something changes.
    frames(s, 2);
    near(rx(2), 100.0, 0.0, "still");
}

void anchor_and_parent()
{
    ui::ViewTest s;
    frames(s, 3);

    const std::vector<dil::Item*>& top = *s.root().child_list();
    dil::Item* home  = top[2];
    dil::Item* dock  = top[3];
    dil::Item* tag   = top[4];
    dil::Item* rider = top[5];
    dil::Item* stage = top[1];
    dil::Item* chip  = (*home->child_list())[0];

    near(tag->frame.x, 0.0, 0.0, "tag on the left");
    near(chip->frame.x, 30.0, 0.0, "chip in home, at 30, 410 (x)");
    near(chip->frame.y, 410.0, 0.0, "chip in home, at 30, 410 (y)");

    // ---- forwards --------------------------------------------------------------------
    tap(s, 1);
    check(s.state() == ui::ViewTestState::moved, "moved");
    near(tag->frame.x, 0.0, 1e-4, "the frame of the change: the tag is where it was");
    check(chip->parent == stage, "the chip is held in `via`");
    near(chip->frame.x, 30.0, 1e-3, "and has not moved on the screen (x)");
    near(chip->frame.y, 410.0, 1e-3, "and has not moved on the screen (y)");

    frames(s, 5);
    near(tag->frame.x, 360.0 * in_cubic(0.5), 1e-3, "AnchorAnimation: half way along InCubic");
    near(rider->frame.x, tag->frame.x + 40.0, 1e-3, "what follows the tag follows it");
    near(chip->frame.x, 300.0 + (-270.0 + (5.0 + 270.0) * 0.5), 1e-3,
         "ParentAnimation: x half way from where it was to 5, in dock's terms");
    near(chip->frame.y, 400.0 + (10.0 + (5.0 - 10.0) * 0.5), 1e-3, "and y");
    check(chip->parent == stage, "still in `via` while it moves");

    frames(s, 5);
    near(tag->frame.x, 360.0, 0.0, "AnchorAnimation: at the right edge");
    check(chip->parent == dock, "the animation over: the chip is in dock");
    near(chip->frame.x, 305.0, 1e-4, "at 5, 5 in dock (x)");
    near(chip->frame.y, 405.0, 1e-4, "at 5, 5 in dock (y)");

    // ---- backwards: the same transition reversed --------------------------------------
    tap(s, 1);
    check(s.state() == ui::ViewTestState::base, "back to base");
    check(chip->parent == stage, "through `via` again");
    near(chip->frame.x, 305.0, 1e-3, "without moving on the screen");
    frames(s, 5);
    near(tag->frame.x, 360.0 + (0.0 - 360.0) * (1.0 - in_cubic(0.5)), 1e-3,
         "reversed: the tag half way along 1 - InCubic(1 - t)");
    near(chip->frame.x, 20.0 + (285.0 + (10.0 - 285.0) * 0.5), 1e-3,
         "reversed: the chip half way home, in home's terms");
    frames(s, 5);
    near(tag->frame.x, 0.0, 0.0, "back on the left");
    check(chip->parent == home, "the chip is home");
    check(home->child_list()->size() == 1 && (*home->child_list())[0] == chip, "at its place");
    near(chip->frame.x, 30.0, 1e-4, "at 10, 10 in home (x)");
    near(chip->frame.y, 410.0, 1e-4, "at 10, 10 in home (y)");

    // ---- interrupted: sent back half way ----------------------------------------------
    tap(s, 1);
    frames(s, 4);
    const float tag_mid  = tag->frame.x;
    const float chip_mid = chip->frame.x;
    tap(s, 1);   // two frames: the change lands in the second
    check(chip->parent == stage, "interrupted: still held in `via`");
    near(tag->frame.x, 360.0 * in_cubic(0.5), 1e-3, "interrupted: the tag had got to 50 ms");
    (void)tag_mid;
    (void)chip_mid;
    frames(s, 11);
    near(tag->frame.x, 0.0, 0.0, "interrupted: back on the left");
    check(chip->parent == home, "interrupted: the chip is home");
    near(chip->frame.x, 30.0, 1e-4, "interrupted: at 10, 10 in home");
}

} // namespace

int main()
{
    row_transitions();
    printf("ok   a Row's add and move, and a binding reading a child as it moves\n");
    anchor_and_parent();
    printf("ok   AnchorAnimation and ParentAnimation's via, both ways and interrupted\n");
    printf("\n%d of %d checks passed\n", checks - failures, checks);
    return failures ? 1 : 0;
}
