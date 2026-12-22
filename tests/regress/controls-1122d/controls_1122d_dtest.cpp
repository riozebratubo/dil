// Controls review 30 (2026-11-22): the fixes, one suite each.
//
//   .\tests\regress\dtest-run.ps1 -Dir controls-1122d -Dil controls-1122d-probe.dil -Cpp controls_1122d_dtest.cpp [-Style x]
#include "controls-1122d-probe.dil.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <math.h>
#include <stdio.h>

#include <vector>

using dil::test::Screen;
using P = ui::Controls1122dProbe;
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

// Two fingers about (200, 200), `from` and then `to` dp either side of it.
void spread(S& s, float from, float to, bool press_first, int steps = 10)
{
    if (press_first)
    {
        s.press(1, 200.0f - from, 200.0f);
        s.press(2, 200.0f + from, 200.0f);
    }
    for (int i = 1; i <= steps; ++i)
    {
        const float d = from + (to - from) * (float)i / (float)steps;
        s.move(1, 200.0f - d, 200.0f);
        s.move(2, 200.0f + d, 200.0f);
    }
}

void lift(S& s, float at)
{
    s.release(1, 200.0f - at, 200.0f);
    s.release(2, 200.0f + at, 200.0f);
    s.frames(2);
}

// The populate Column: the root's child holding the 200 rows.
dil::Item* column_of(S& s)
{
    if (const std::vector<dil::Item*>* k = s.root().child_list())
        for (dil::Item* it : *k)
            if (const std::vector<dil::Item*>* in = it->child_list())
                if (in->size() == 200)
                    return it;
    return nullptr;
}

} // namespace

// ---- 7. PinchHandler: points that meet --------------------------------------

// 10 dp either side, closed onto one point, then opened to 20 either side:
// the frame they met is passed over and the scale comes out at 20 / 10 = 2.
// Before, the meeting dropped the scale to minimumScale (0.01) and froze it.
DIL_TEST(R30Pinch, points_that_meet_do_not_freeze_the_pinch)
{
    S s(opts());
    s.frames(2);
    spread(s, 10.0f, 0.0f, true, 5);
    VERIFY(s->pinching());
    spread(s, 0.0f, 20.0f, false, 10);
    COMPARE_NEAR(s->zoom(), 2.0, 0.05);
    lift(s, 20.0f);
    VERIFY(!s->pinching());
}

// ---- 5. CodeView: the widest row follows the font ---------------------------

DIL_TEST(R30CodeView, the_rows_narrow_when_the_font_shrinks)
{
    S s(opts());
    s.frames(4);
    const double wide = s->cvRowWidth();
    const double cw   = s->cvCharWidth();
    VERIFY(wide > 300.0);
    s.call_with([&](P& x, const dil::Ctx& c) { x.fn_setFont(c, 10.0); });
    s.frames(4);
    const double cw2  = s->cvCharWidth();
    const double want = s->cvLongest() * cw2 + cw2 * 2;
    printf("  row %.1f (char %.2f) -> %.1f (char %.2f), longest %d, want %.1f\n", wide, cw, s->cvRowWidth(), cw2,
           (int)s->cvLongest(), want);
    VERIFY(cw2 < cw * 0.75);
    // As wide as the text now draws (a row may still measure a little wider
    // than its columns), not as it drew at 20 px.
    VERIFY(s->cvRowWidth() < wide * 0.75);
    COMPARE_NEAR(s->cvRowWidth(), want, cw2 * 1.5);
}

// ---- 6. TimePicker: a small dial ---------------------------------------------

DIL_TEST(R30TimePicker, a_small_dial_keeps_its_inner_ring_inside)
{
    S s(opts());
    s.frames(2);
    // 120 dp: the fixed insets put the inner ring at 60 - 76 = -16.
    VERIFY(s->tpInner() > 0.0);
    VERIFY(s->tpInner() < s->tpOuter());
    COMPARE_NEAR(s->tpOuter(), 60.0 - 30.0 * 120.0 / 256.0, 0.01);
    COMPARE_NEAR(s->tpInner(), 60.0 - 76.0 * 120.0 / 256.0, 0.01);
    // The default dial is as it was.
    s.call_with([&](P& x, const dil::Ctx& c) { x.fn_setDial(c, 256.0); });
    s.frames(2);
    COMPARE_NEAR(s->tpOuter(), 98.0, 0.01);
    COMPARE_NEAR(s->tpInner(), 52.0, 0.01);
}

// ---- 4. Positioner transitions: targetIndexes shared -------------------------

// Each row slides in from 100 dp right of its place over
// targetIndexes.length * 2 = 400 ms: halfway (about 50 dp out) at 200 ms,
// home by 500, every row the same -- each run sees the whole pass's list.
DIL_TEST(R30Transitions, every_run_sees_the_passes_targets)
{
    S s(opts());
    s.frame();
    dil::Item* col = column_of(s);
    VERIFY(col != nullptr);
    if (!col)
        return;
    s.advance(200);
    const std::vector<dil::Item*>& rows = *col->child_list();
    const float first = rows[0]->frame.x - col->frame.x, last = rows[199]->frame.x - col->frame.x;
    printf("  out at 200 ms: first %.2f, last %.2f\n", first, last);
    VERIFY(first > 30.0f && first < 70.0f);
    COMPARE_NEAR(last, first, 0.5f);
    s.advance(300);
    for (dil::Item* r : rows)
        COMPARE_NEAR(r->frame.x - col->frame.x, 0.0f, 0.01f);
}
