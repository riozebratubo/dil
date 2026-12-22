// docs/ANIMATION.md, "Testing animations": every step of the guide's card,
// on DIL Test's virtual clock. frame() is one frame of ScreenOptions::dt
// (1/60 s unless a test says otherwise), advance(ms) runs frames until that
// much virtual time has passed, settle() runs them until nothing moves.

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include "fade_card.dil.h"
#include "page_flow.dil.h"
#include "spring_card.dil.h"
#include "swipe_card.dil.h"

#include <math.h>

using dil::test::Screen;
using dil::test::ScreenOptions;

// ---- step 1: the entrance and the fade -------------------------------------

DIL_TEST(FadeCard, enters_over_600_ms)
{
    Screen<ui::FadeCard> s;
    s.frame();
    VERIFY(s->appear() < 0.2f);            // just started
    s.advance(300);
    VERIFY(s->appear() > 0.6f);            // OutCubic: most of the way at half time
    VERIFY(s->appear() < 1.0f);
    VERIFY(s.settle());
    COMPARE(s->appear(), 1.0f);
    COMPARE(s->vis(), 1.0f);
}

DIL_TEST(FadeCard, the_same_moment_at_60_and_120_hz)
{
    ScreenOptions fast;
    fast.dt = 1.0f / 120.0f;
    Screen<ui::FadeCard> a;
    Screen<ui::FadeCard> b(fast);
    a.advance(250);
    b.advance(250);
    // The clock is real time, so the frame rate does not change where it is.
    VERIFY(fabsf(a->appear() - b->appear()) < 0.03f);
}

DIL_TEST(FadeCard, hiding_fades_out_in_250_ms)
{
    Screen<ui::FadeCard> s;
    VERIFY(s.settle());
    s->set_shown(false);
    s.frame();                             // a write from C++ lands on the next frame
    s.advance(120);
    VERIFY(s->vis() > 0.0f);
    VERIFY(s->vis() < 1.0f);
    s.advance(200);
    COMPARE(s->vis(), 0.0f);
}

// ---- step 2: the spring ----------------------------------------------------

DIL_TEST(SpringCard, overshoots_and_settles_open)
{
    Screen<ui::SpringCard> s;
    VERIFY(s.settle());
    s.tap(100, 40);                        // on the card
    VERIFY(s->open());
    float peak = 0.0f;
    for (int i = 0; i < 240 && !dil::take_frame_wants().idle(); ++i)
    {
        s.frame();
        peak = fmaxf(peak, s->t());
    }
    VERIFY(peak > 1.02f);                  // damping 0.26 rings past the target
    VERIFY(fabsf(s->t() - 1.0f) < 0.01f);
}

DIL_TEST(StateCard, opens_with_its_state)
{
    Screen<ui::StateCard> s;
    VERIFY(s.settle());
    s.tap(100, 40);
    VERIFY(s->state() == ui::StateCardState::open);
    VERIFY(s.settle());
    s.tap(100, 40);
    VERIFY(s->state() == ui::StateCardState::base);
}

// ---- step 3: the swipe -----------------------------------------------------

DIL_TEST(SwipeCard, a_short_slow_drag_springs_back)
{
    Screen<ui::SwipeCard> s;
    VERIFY(s.settle());
    s.swipe_at(200, 150, 60, 0, 600);      // 60 dp at 100 dp/s: neither far nor fast
    VERIFY(s->offset() > 20.0f);           // still out where the finger left it
    VERIFY(s.settle());
    VERIFY(fabsf(s->offset()) < 0.5f);
    COMPARE(s->dismissed(), 0);
}

DIL_TEST(SwipeCard, a_fast_flick_dismisses)
{
    Screen<ui::SwipeCard> s;
    VERIFY(s.settle());
    // 16 dp a frame (960 dp/s), lifted 96 dp out: short of 35% of the card,
    // so only the speed can send it. Written out rather than swipe_at(),
    // which lifts where its last move was -- a sample standing still, which
    // the velocity fit rightly reads as the finger slowing down.
    s.press(1, 200, 150);                  // pointer 1, in dp
    for (int i = 1; i <= 5; ++i)
        s.move(1, 200 + 16.0f * i, 150);
    s.release(1, 200 + 96.0f, 150);
    VERIFY(s->dismissed() == 0 && s->flingTo() > 0.0f);   // on its way out
    // ...and really going out: the throw animates to the flingTo the handler
    // has just written. (A handler run by input always saw it; one run while
    // bindings are recomputed did not until dilc refreshed an animation's
    // bindings at restart() -- controls review pass 22, probe controls-1022.)
    s.advance(150);
    VERIFY(s->offset() > 0.5f * s->flingTo());
    VERIFY(s.settle());
    COMPARE(s->dismissed(), 1);
    COMPARE(s->offset(), 0.0f);
    COMPARE(s->enter(), 1.0f);             // the next card is up
}

DIL_TEST(SwipeCard, a_long_slow_drag_dismisses_to_the_left)
{
    Screen<ui::SwipeCard> s;
    VERIFY(s.settle());
    s.swipe_at(200, 150, -150, 0, 1500);   // slow, but past 35% of the card
    VERIFY(s->flingTo() < 0.0f);
    VERIFY(s.settle());
    COMPARE(s->dismissed(), 1);
}

// ---- step 4: the page ------------------------------------------------------

DIL_TEST(PageFlow, the_page_is_choreographed_by_the_stack)
{
    Screen<ui::PageFlow> s;
    VERIFY(s.settle());
    s.tap(100, 60);                        // the card on the list page
    VERIFY(s->entering());
    s.advance(100);
    VERIFY(s->k() > 0.0f);
    VERIFY(s->k() < 1.0f);
    VERIFY(s.settle());
    COMPARE(s->k(), 1.0f);
    VERIFY(!s->entering());
}
