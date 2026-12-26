// Controls review 28 (2026-11-22) #2: the ripple goes on out as it fades.
// Material, Material You and material2 only:
//
//   .\tests\regress\dtest-run.ps1 -Dir controls-1122b -Dil ripple-1122b-probe.dil -Cpp ripple_1122b_dtest.cpp -Style material
#include "ripple-1122b-probe.dil.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <vector>

using dil::test::Screen;
using P = ui::Ripple1122bProbe;
using S = Screen<P>;

namespace {

dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 300.0f;
    o.height = 200.0f;
    o.scale  = 1.0f;
    return o;
}

// The widest Rectangle in `it` or anything it holds.
void widest_in(dil::Item* it, dil::Item*& best, int depth = 0)
{
    const std::vector<dil::Item*>* kids = it ? it->child_list() : nullptr;
    if (!kids || depth > 4)
        return;
    for (dil::Item* k : *kids)
    {
        if (dynamic_cast<dil::Rectangle*>(k) && (!best || k->frame.w > best->frame.w))
            best = k;
        widest_in(k, best, depth + 1);
    }
}

// The square layer's wave: its widest Rectangle (out past the farthest
// corner, so wider than the layer and its veil) -- in the layer or in the
// Ripple it holds (common/ripple.dil, from 2026-12-25e).
dil::Item* wave_of(S& s)
{
    const std::vector<dil::Item*>* k = s.root().child_list();
    if (!k || k->empty())
        return nullptr;
    dil::Item* best = nullptr;
    widest_in((*k)[0], best);
    return best;
}

void press(S& s, bool on)
{
    s.call_with([&](P& x, const dil::Ctx& c) { x.fn_press(c, on); });
}

} // namespace

DIL_TEST(R28Ripple, a_quick_tap_grows_on_while_it_fades)
{
    S s(opts());
    s.advance(100);
    dil::Item* w = wave_of(s);
    EXPECT(w != nullptr);
    if (!w)
        return;
    EXPECT_GT(w->frame.w, 100.5f);

    press(s, true);
    s.advance(80);
    const float scale_at_lift = w->scale;
    const float grow_at_lift  = (float)s->rdGrow();
    EXPECT_GT(scale_at_lift, 0.2f);
    EXPECT_LT(scale_at_lift, 0.95f);
    EXPECT_GT(w->opacity, 0.0f);
    EXPECT_GT((float)s->rdFade(), 0.0f);

    press(s, false);
    s.advance(60);
    // Still going out, not back.
    EXPECT_GT(w->scale, scale_at_lift);
    EXPECT_GT((float)s->rdGrow(), grow_at_lift);

    s.advance(600);
    EXPECT_NEAR(w->scale, 1.0f, 0.01f);
    EXPECT_NEAR(w->opacity, 0.0f, 0.01f);
    EXPECT_NEAR((float)s->rdGrow(), 1.0f, 0.01f);
    EXPECT_NEAR((float)s->rdFade(), 0.0f, 0.01f);

    // The next press starts from nothing again.
    press(s, true);
    s.advance(16);
    // Without the reset to 0 it would stay at 1, where the last one ended.
    // The first frame after an idle spell takes a long step, so the bound is
    // loose.
    EXPECT_LT(w->scale, 0.9f);
    EXPECT_LT((float)s->rdGrow(), 0.9f);
    press(s, false);
    s.advance(600);
}
