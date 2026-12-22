// The DIL framework review of 2026-11-06 (whole-DIL read): each check failed
// before its fix. Built and run by tests\regress\dtest-run.ps1 (and by
// tests\regress\probes-material-bundle.ps1).
//
//   .\tests\regress\framework-1106\framework-1106-dtest.ps1
#include "framework-1106.dil.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <math.h>

using dil::test::Screen;

namespace {

dil::test::ScreenOptions opts(float w, float h)
{
    dil::test::ScreenOptions o;
    o.width  = w;
    o.height = h;
    o.scale  = 1.0f;
    return o;
}

} // namespace

// A created instance handed to another component's list (writing its parent
// from there: Created::adopt) kept its Wake linked to the first owner's. A
// change in it then woke a component that no longer drives it, and once that
// one was destroyed, marking it wrote into freed memory.
DIL_TEST(R1106Adopt, a_moved_instance_wakes_its_new_owner)
{
    Screen<ui::R1106Adopt> s(opts(300.0f, 200.0f));
    s.frames(2);
    s.call(&ui::R1106Adopt::fn_step_make);
    s.frames(2);
    ui::R1106Card* card = s->card().get();
    VERIFY(card != nullptr);
    VERIFY(s->maker().get() != nullptr);
    COMPARE(card->dil_wake_.up, &s->maker().get()->dil_wake_);   // made by the maker: its Wake

    s.call(&ui::R1106Adopt::fn_step_move);
    s.frames(2);
    // The root's own list holds it now, and its Wake leads to the root's.
    COMPARE(card->dil_wake_.up, &s->dil_wake_);

    s.call(&ui::R1106Adopt::fn_step_drop);
    s.frames(3);
    VERIFY(!s->maker().valid());
    VERIFY(s->card().valid());
    COMPARE(card->dil_wake_.up, &s->dil_wake_);

    // A change in it is laid out: its holder recomputes it.
    s.call(&ui::R1106Adopt::fn_step_bump);
    s.frames(3);
    COMPARE(card->taps(), 5);
    COMPARE(card->dil_item_().frame.h, 15.0f);
}

// A horizontal ScrollBar along a view laid out right to left (Flickable's
// flip_x) put its handle by the scroll counted from the content's right end
// as though it were counted from the left: at the view's start the handle sat
// at the left end of the track, where the reference's (and position()) is at the right.
DIL_TEST(R1106Bar, a_right_to_left_bar_shows_its_handle_where_expected)
{
    Screen<ui::R1106Bar> s(opts(300.0f, 200.0f));
    s.frames(4);
    dil::ScrollBar* hb = s.find("#hb").as<dil::ScrollBar>();
    VERIFY(hb != nullptr);
    const dil::Item* hh = hb->content_item;   // the handle: the bar's own part, not in the tree
    VERIFY(hh != nullptr);
    VERIFY(fabsf(hb->size() - 0.25f) < 0.01f);
    VERIFY(fabsf(hb->position() - 0.75f) < 0.01f);   // the position at the start, right to left
    const float len = hb->frame.w;
    VERIFY(len > 0.0f);
    const float at  = (hh->frame.x - hb->frame.x) / len;
    VERIFY2(fabsf(at - 0.75f) < 0.02f, "the handle is at the right end of the track, as position() says");
    VERIFY(fabsf(hh->frame.w / len - 0.25f) < 0.02f);
}

// An ImageData's width and height are fields a script may write; putImageData
// and drawImage(ImageData) sized their buffers from them unchecked (terabytes
// here -- an abort -- and on a 32-bit build a short buffer handed to the GPU
// as the full texture). Such a one draws nothing now, as one too large for
// createImageData is.
DIL_TEST(R1106Canvas, an_image_data_grown_by_its_script_draws_nothing)
{
    Screen<ui::R1106Canvas> s(opts(100.0f, 100.0f));
    s.frames(3);
    VERIFY2(s->painted(), "onPaint ran to its end");
}
