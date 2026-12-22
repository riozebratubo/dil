// Controls review PASS 22 (2026-10-22). See controls-1022-probe.dil for the
// screen and findings.md for the results.
//
//   .\tests\regress\dtest-run.ps1 -Dir controls-1022 -Dil controls-1022-probe.dil -Cpp controls_1022_dtest.cpp
#include "controls-1022-probe.dil.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"
#include "dil/runtime/dil_keycodes.h"
#include "dil/runtime/dil_pick.h"

#include <math.h>
#include <string>

using dil::test::Screen;
using Probe = ui::ControlsProbe1022;

namespace {

dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 640.0f;
    o.height = 500.0f;
    o.scale  = 1.0f;   // px == dp
    o.dt     = 1.0f / 60.0f;
    return o;
}

std::string num(double v) { return std::to_string(v); }

std::string rect_s(const dil::Rect& r)
{
    return "(" + num(r.x) + ", " + num(r.y) + ", " + num(r.w) + " x " + num(r.h) + ")";
}

} // namespace

DIL_TEST(ControlsPass22, stack_view_busy_eats_presses)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::Rect b = s.find("#homeBtn").rect();
    s.call(&Probe::fn_pushB);
    s.frames(3);   // the slide has started; page B is still mostly off to the right
    EXPECT2(s.find("#homeBtn").rect().w > 0.0f, "home's button is still drawn under the incoming page");
    s.press(1, b.x + b.w * 0.5f, b.y + b.h * 0.5f);   // scale 1: px == dp
    s.release(1, b.x + b.w * 0.5f, b.y + b.h * 0.5f);
    s.settle();
    EXPECT2(s->homeClicks() == 0,
            "a tap on the page under a push that is still sliding: clicked " + num(s->homeClicks())
            + " times; the StackView eats presses while busy");
}

DIL_TEST(ControlsPass22, stack_view_insert_top_at_zero_tells_both)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    s.call(&Probe::fn_pushB);
    s.settle();
    s.call(&Probe::fn_zeroCounts);
    s.call(&Probe::fn_insertTopAtZero);
    s.settle();
    EXPECT2(s->stDepth() == 2 && s->topIsA(), "insertItem(0, B) on [A, B]: A is the top now");
    EXPECT2(s->bDeact() == 1, "B stopped being the top: deactivated " + num(s->bDeact()) + " times; want 1");
    EXPECT2(s->aAct() == 1, "A became the top: activated " + num(s->aAct()) + " times; want 1");
}

DIL_TEST(ControlsPass22, nested_stack_back_pops_inner_first)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    s.call(&Probe::fn_nestOpen);
    s.settle();
    EXPECT2(s->outerDepth() == 2 && s->innerDepth() == 2, "outer [home, detail], inner [one, two]");
    s.back();
    s.settle();
    EXPECT2(s->innerDepth() == 1 && s->outerDepth() == 2,
            "Back: inner depth " + num(s->innerDepth()) + ", outer depth " + num(s->outerDepth())
            + "; want the inner stack (on the page shown) popped first: 1 and 2");
}

DIL_TEST(ControlsPass22, stack_view_custom_transition_page_fills)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    s.call(&Probe::fn_ctPush);
    const dil::Rect mid = s.find("#ctBFill").rect();
    s.settle();
    const dil::Rect box = s.find("#ct").rect();
    const dil::Rect b   = s.find("#ctBFill").rect();
    {
        const dil::test::Bitmap g = s.grab();
        const int px = (int)(box.x + box.w * 0.5f), py = (int)(box.y + box.h * 0.5f);
        if (g.ok())
        {
            const uint8_t* p = &g.rgba[((size_t)py * (size_t)g.w + (size_t)px) * 4];
            printf("custom: centre pixel %02x%02x%02x (A #80c080, B #c08080)\n", p[0], p[1], p[2]);
            EXPECT2(p[0] == 0xc0 && p[1] == 0x80, "pushEnter opacity, settled: the box shows page B's colour");
        }
    }
    printf("custom: depth %d customMs %.0f pushEnter.property '%s'\n", (int)s->ctDepth(), (double)s->ctMs(),
           std::string(s->ctProp()).c_str());
    printf("custom: ctA %s ctB %s ctBFill %s; slide stack: pageA %s\n", rect_s(s.find("#ctA").rect()).c_str(),
           rect_s(s.find("#ctB").rect()).c_str(), rect_s(b).c_str(), rect_s(s.find("#pageA").rect()).c_str());
    EXPECT2(fabsf(mid.w - box.w) <= 1.0f && fabsf(mid.h - box.h) <= 1.0f,
            "pushEnter opacity, mid-move: page B is " + rect_s(mid) + "; the box is " + rect_s(box));
    EXPECT2(fabsf(b.x - box.x) <= 1.0f && fabsf(b.w - box.w) <= 1.0f && fabsf(b.h - box.h) <= 1.0f,
            "pushEnter opacity, settled: page B is " + rect_s(b) + "; the box is " + rect_s(box));
    EXPECT2(fabsf((float)s->ctBOpacity() - 1.0f) < 0.01f, "page B ends at opacity " + num(s->ctBOpacity()));
    EXPECT2(!s->ctAShown(), "the page under is hidden once the move is over");
}

DIL_TEST(ControlsPass22, swipe_view_index_past_end_stays_on_a_page)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    s.call(&Probe::fn_swipeTo1);
    s.settle();
    const dil::Rect v = s.find("#sw").rect();
    EXPECT2(fabsf(s.find("#sw1").rect().x - v.x) <= 1.0f, "currentIndex 1: the second page is in view");
    s.call(&Probe::fn_swipeTo5);
    s.settle();
    bool shown = false;
    std::string where;
    for (const char* id : { "#sw0", "#sw1", "#sw2" })
    {
        const dil::Rect r = s.find(id).rect();
        where += std::string(" ") + id + " x " + num(r.x);
        shown = shown || fabsf(r.x - v.x) <= 1.0f;
    }
    EXPECT2(shown, "SwipeView of 3 pages, currentIndex = 5: no page is in view (" + where
                   + "); the ListView ignores an index past its count and keeps showing a page");
}

DIL_TEST(ControlsPass22, toast_in_narrow_box_not_negative)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    s.call(&Probe::fn_toast);
    s.frames(20);
    const dil::Rect l = s.find("text:'Saved'").rect();
    EXPECT2(l.w >= 0.0f, "a toast in a 30 wide ToastManager: its text is " + rect_s(l) + " (negative width)");
}

DIL_TEST(ControlsPass22, stack_view_custom_transition_alone)
{
    Screen<ui::ControlsProbe1022Ct> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    s.call(&ui::ControlsProbe1022Ct::fn_pushBoth);
    s.settle();
    const dil::Rect c = s.find("#ctB").rect();
    const dil::Rect l = s.find("#slB").rect();
    EXPECT2(c.w > 290.0f, "pushEnter opacity alone: page B is " + rect_s(c) + "; the sliding twin's is " + rect_s(l));
}

DIL_TEST(ControlsPass22, stack_view_custom_transition_second_move)
{
    Screen<ui::ControlsProbe1022Ct> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    s.call(&ui::ControlsProbe1022Ct::fn_pushBoth);
    s.settle();
    s.call(&ui::ControlsProbe1022Ct::fn_popCt);
    s.settle();
    s.call(&ui::ControlsProbe1022Ct::fn_pushCt);
    s.settle();
    const dil::Rect c = s.find("#ctB").rect();
    EXPECT2(c.w > 290.0f, "pushEnter opacity, pushed a second time: page B is " + rect_s(c));
}

DIL_TEST(ControlsPass22, stack_view_custom_transition_trace)
{
    Screen<ui::ControlsProbe1022Ct> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    s.call_with([](ui::ControlsProbe1022Ct& p, const dil::Ctx& c) {
        p.fn_pushCt(c);
        printf("trace: in the handler slide %.3f customMs %.0f\n", (double)p.ctSlide(), (double)p.ctMs());
    });
    for (int i = 0; i < 4; ++i)
    {
        s.frames(1);
        printf("trace: frame %d slide %.3f customMs %.0f B %s\n", i, (double)s->ctSlide(), (double)s->ctMs(),
               rect_s(s.find("#ctB").rect()).c_str());
    }
    EXPECT2(true, "trace only");
}

DIL_TEST(ControlsPass22, animation_reads_binding_written_before_restart)
{
    using A = ui::ControlsProbe1022Anim;
    Screen<A> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    s.call(&A::fn_goTo);
    s.settle();
    EXPECT2(fabsf((float)s->v() - 50.0f) < 0.01f,
            "goal = 50; anim.restart() with `to: root.goal`: v ends at " + num(s->v()) + "; expected: 50");
    s.call(&A::fn_goMs);   // runs 6 frames (100 ms) before we look
    const double mid = s->w();
    EXPECT2(mid > 0.05 && mid < 0.95,
            "ms = 300; anim.restart() with `duration: root.ms`: 100 ms in, w is " + num(mid)
            + "; expected: about a third (0 ms duration jumps to 1)");
}

DIL_TEST(ControlsPass22, busy_indicator_under_hidden_parent_goes_idle)
{
    Screen<ui::ControlsProbe1022Busy> s(opts());
    EXPECT2(s.settle(600), "a running BusyIndicator inside a hidden Item: the screen settles (asks for no more frames)");
}

DIL_TEST(ControlsPass22Fix, animation_refresh_keeps_broken_binding_and_reaches_groups)
{
    using A = ui::ControlsProbe1022Anim;
    Screen<A> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    s.call(&A::fn_goBroken);
    s.settle();
    EXPECT2(fabsf((float)s->v() - 7.0f) < 0.01f, "toAnim.to = 7 written, then goal = 90: v ends at " + num(s->v()) + "; want 7");
    s.call(&A::fn_goSeq);
    s.settle();
    EXPECT2(fabsf((float)s->u() - 33.0f) < 0.01f, "far = 33; seq.restart(): the inner animation ends at " + num(s->u()));
}

DIL_TEST(ControlsPass22Fix, animation_running_true_reads_fresh_binding)
{
    using A = ui::ControlsProbe1022Anim;
    Screen<A> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    s.call(&A::fn_goRun);
    s.settle();
    EXPECT2(fabsf((float)s->v() - 21.0f) < 0.01f, "goal = 21; toAnim.running = true: v ends at " + num(s->v()));
}

DIL_TEST(ControlsPass22Fix, color_inputs_keep_hsv_saturation_on_black)
{
    using C = ui::ControlsProbe1022Ci;
    Screen<C> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    s.call_with([](C& p, const dil::Ctx&) { p.ci().box().set_currentIndex(2); });   // HSV
    s.settle();
    s.call_with([](C& p, const dil::Ctx& c) { p.fn_ciApply(c, 1, "50%"); });
    s.settle();
    const std::string sat = std::string(s->ci().f1().text());
    EXPECT2(sat == "50%", "black, HSV mode, S typed 50%: the field shows '" + sat + "'");
    s.call_with([](C& p, const dil::Ctx& c) { p.fn_ciApply(c, 2, "100%"); });
    s.settle();
    const std::string sat2 = std::string(s->ci().f1().text());
    EXPECT2(sat2 == "50%", "then V typed 100%: S still shows '" + sat2 + "'");
}

DIL_TEST(ControlsPass22Fix, swipe_view_vertical)
{
    using V = ui::ControlsProbe1022Sv;
    Screen<V> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::Rect p0 = s.find("#v0").rect();
    const dil::Rect p1 = s.find("#v1").rect();
    EXPECT2(fabsf(p0.w - 200.0f) <= 1.0f && fabsf(p0.h - 100.0f) <= 1.0f && fabsf(p1.y - 100.0f) <= 1.0f &&
                fabsf(p1.x) <= 1.0f,
            "vertical: page 0 " + rect_s(p0) + ", page 1 " + rect_s(p1) + "; want 200 x 100 each, stacked down");
    s.swipe_at(100.0f, 80.0f, 0.0f, -70.0f, 200);
    s.settle();
    EXPECT2(s->idx() == 1 && fabsf(s.find("#v1").rect().y) <= 1.0f,
            "a swipe up: index " + num(s->idx()) + ", page 1 at " + rect_s(s.find("#v1").rect()));
    s.call(&V::fn_goTo2);
    s.settle();
    EXPECT2(fabsf(s.find("#v2").rect().y) <= 1.0f, "currentIndex 2: page 2 at " + rect_s(s.find("#v2").rect()));
    s.call(&V::fn_flip);
    s.settle();
    const dil::Rect q2 = s.find("#v2").rect();
    const dil::Rect q0 = s.find("#v0").rect();
    EXPECT2(fabsf(q2.x) <= 1.0f && fabsf(q2.y) <= 1.0f && fabsf(q2.h - 100.0f) <= 1.0f && fabsf(q0.y) <= 1.0f,
            "flipped to Dil.Horizontal on page 2: page 2 " + rect_s(q2) + ", page 0 " + rect_s(q0));
}

DIL_TEST(ControlsPass22Fix, page_indicator_delegate)
{
    using P = ui::ControlsProbe1022Pi;
    Screen<P> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::Rect r = s.find("#pi").rect();
    EXPECT2(r.w > 4 * 20.0f, "four 20 dp delegates: the indicator is " + rect_s(r));
    // The third dot's centre: padding + 2 * (20 + spacing) + 10, read from the box.
    const float sp = (r.w - 4 * 20.0f) / 5.0f;   // padding == spacing in every theme
    const float x3 = r.x + sp + 2.0f * (20.0f + sp) + 10.0f;
    s.press(1, x3, r.y + r.h * 0.5f);
    s.release(1, x3, r.y + r.h * 0.5f);
    s.settle();
    EXPECT2(s->piCur() == 2 && s->tapped() == 2, "tap on the third delegate: current " + num(s->piCur()));
    const dil::Rect d = s.find("#pd").rect();
    s.press(1, d.x + d.w - 2.0f, d.y + d.h * 0.5f);
    s.release(1, d.x + d.w - 2.0f, d.y + d.h * 0.5f);
    s.settle();
    EXPECT2(s->pdCur() == 2, "default dots, tap at the right end: current " + num(s->pdCur()));
}

namespace {
dil::platform::PickDone g_folder_done;
std::string             g_folder_title;
bool fake_folder(const dil::platform::FolderRequest& q, dil::platform::PickDone done)
{
    g_folder_title = q.title;
    g_folder_done  = std::move(done);
    return true;
}
} // namespace

DIL_TEST(ControlsPass22Fix, folder_dialog)
{
    using F = ui::ControlsProbe1022Fd;
    {
        Screen<F> s(opts());
        EXPECT2(s.settle(), "the screen settles");
        dil::platform::set_folder_hook(nullptr);
        s.call(&F::fn_go);
        s.settle();
        EXPECT2(s->rej() == 1 && s->acc() == 0, "no folder picker on this host: rejected at once");
    }
    Screen<F> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    dil::platform::set_folder_hook(&fake_folder);
    s.call(&F::fn_go);
    EXPECT2(g_folder_title == "Pick" && (bool)g_folder_done, "the picker was asked, titled 'Pick'");
    dil::platform::PickResult r;
    r.ok   = true;
    r.path = "C:/exports";
    g_folder_done(r);
    s.settle();
    EXPECT2(s->acc() == 1 && std::string(s->folder()) == "C:/exports",
            "picked: accepted " + num(s->acc()) + ", selectedFolder '" + std::string(s->folder()) + "'");
    s.call(&F::fn_go);
    g_folder_done(dil::platform::PickResult{});
    s.settle();
    EXPECT2(s->rej() == 1 && std::string(s->folder()) == "C:/exports", "cancelled: rejected, the folder kept");
    dil::platform::set_folder_hook(nullptr);
}
