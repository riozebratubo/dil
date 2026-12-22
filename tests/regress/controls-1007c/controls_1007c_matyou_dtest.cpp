// Controls review PASS 8, Material You: the switch thumb follows a drag.
// See controls-1007c-matyou-probe.dil; run with -Style materialyou.
#include "controls-1007c-matyou-probe.dil.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <string>
#include <vector>

using dil::test::Screen;
using Probe = ui::ControlsProbe1007cM;

namespace {

dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 420.0f;
    o.height = 300.0f;
    o.scale  = 1.0f;   // px == dp
    return o;
}

// The thumb: the smallest visible square Rectangle under the switch (the
// track is wider than tall, the state layer's circle is 40 dp, the thumb 16
// to 28).
const dil::Item* thumb_of(const dil::Item* it)
{
    const dil::Item* best = nullptr;
    if (const std::vector<dil::Item*>* kids = it->child_list())
        for (const dil::Item* k : *kids)
        {
            if (!k || !k->visible)
                continue;
            if (dynamic_cast<const dil::Rectangle*>(k) &&
                k->frame.w > 4.0f && k->frame.w <= 32.0f &&
                k->frame.h > 4.0f && k->frame.w == k->frame.h)
                if (!best || k->frame.w < best->frame.w)
                    best = k;
            if (const dil::Item* deeper = thumb_of(k))
                if (!best || deeper->frame.w < best->frame.w)
                    best = deeper;
        }
    return best;
}

float thumb_cx(Screen<Probe>& s)
{
    const dil::Item* t = thumb_of(s.find("#swm").item());
    return t ? t->frame.x + t->frame.w * 0.5f : -1.0f;
}

} // namespace

// Material switch draws its thumb from the drag: mid-drag the thumb has
// moved with the finger, and letting go past halfway checks it.
DIL_TEST(ControlsPass8MatYou, switch_thumb_follows_the_drag)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::Rect r = s.find("#swm").rect();
    const float y  = r.y + r.h * 0.5f;
    const float c0 = thumb_cx(s);
    EXPECT2(c0 > 0.0f, "the thumb is found at rest");

    s.press(0, r.x + 4.0f, y);
    s.move(0, r.x + 14.0f, y);        // past the slop, sideways
    s.move(0, r.x + r.w * 0.75f, y);  // three quarters over
    s.frames(3);
    EXPECT2(s->swmPos() > 0.4, "the control's position follows, at " + std::to_string(s->swmPos()));
    const float c1 = thumb_cx(s);
    EXPECT2(c1 > c0 + 8.0f, "the DRAWN thumb followed the finger mid-drag: centre " +
                                std::to_string(c0) + " -> " + std::to_string(c1));

    s.release(0, r.x + r.w * 0.75f, y);
    s.frames(40);   // the spring
    EXPECT2(s->swmOn(), "let go past halfway, it is on");
    const float c2 = thumb_cx(s);
    EXPECT2(c2 >= c1 - 1.0f, "the thumb settled at the on end: centre " + std::to_string(c2));
}
