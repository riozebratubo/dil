// stack-probe.dil driven through
// dil::test::Screen<T> instead of stack-probe.cpp's hand-rolled frame() loop.
// stack-probe.cpp only ever printed three "past the screen"/blank lines for a
// person to read; this gives them a real pass/fail, so the probe stops being
// one of the "left as manual" cases T9's own notes named. stack-probe.cpp
// itself is unchanged and still builds and runs, per the intermediary-
// artifacts policy.
//
//   .\tests\controls-core\stack-dtest.ps1
#include "stack-probe.dil.h"
#include "theme.dil.h"

#include "dil/runtime/dil_nav.h"
#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <vector>

using dil::test::Screen;

namespace {

dil::test::ScreenOptions opts()
{
    // ScreenOptions::width/height are dp, multiplied by scale to build the
    // region (dil_test_screen.cpp); the original passed 1080x2170 as the
    // region directly (already device px) alongside a 2.75 scale, so the dp
    // values here are that region divided back out, to land on the same px.
    dil::test::ScreenOptions o;
    o.width  = 1080.0f / 2.75f;
    o.height = 2170.0f / 2.75f;
    o.scale  = 2.75f;   // <serial>'s own, matching the original
    o.dt     = 0.016f;
    return o;
}

} // namespace

DIL_TEST(Stack, everything_stays_on_screen)
{
    Screen<ui::StackProbe> s(opts());
    s.frames(5);   // the constructor's own frame is the first of the original's six

    const float bottom = 2170.0f;
    const dil::Rect pages = s->pages().frame;
    const std::vector<dil::Item*>* rk = s->root().child_list();
    const dil::Rect tail = (rk && rk->size() >= 3) ? rk->back()->frame : dil::Rect{};
    const dil::Rect view  = s->view().frame;

    EXPECT2(pages.y + pages.h <= bottom + 0.5f, "the pages stack stays within the region");
    EXPECT2(view.y + view.h <= bottom + 0.5f, "the gallery-shaped ScrollView page stays within the region");
    EXPECT2(tail.y + tail.h <= bottom + 0.5f, "the line under the pages stays within the region");
}

// Review 2026-11-05c: a StackView's page hooks (onActivated, onRemoved...) run
// the app's handlers in the middle of a stack operation, which held its own
// stack's entry by reference across them. A handler that touched StackViews
// with no entry yet grew the registry -- a plain vector, so every entry moved
// and the operation went on reading freed memory -- and one that destroyed
// the view left it reading a destroyed entry. Built with ASan this was a
// use-after-free; now both run through and leave the stacks consistent.
namespace {
int g_owner_a, g_owner_b;
int g_others[64];
} // namespace

DIL_TEST(Stack, page_hooks_may_add_and_drop_stacks)
{
    dil::ItemContainer box;
    dil::Rectangle     p0, p1, p2, p3;
    box.add(&p0);
    box.add(&p1);
    box.add(&p2);
    box.add(&p3);
    dil::stack_init(&g_owner_a, box, &p0);
    dil::stack_push(&g_owner_a, &p1);
    dil::stack_push(&g_owner_a, &p2);
    dil::stack_push(&g_owner_a, &p3);
    EXPECT(dil::stack_depth(&g_owner_a) == 4);

    // Removing p3 makes 64 new stacks: the registry grows several times over.
    dil::StackPageHook grow;
    grow.attach(&p3, dil::StackRemoved,
                [](void*) {
                    for (int& o : g_others)
                        dil::stack_for(&o);
                },
                nullptr);
    int activated = 0;
    dil::StackPageHook up;
    up.attach(&p0, dil::StackActivated, [](void* n) { ++*static_cast<int*>(n); }, &activated);
    EXPECT(dil::stack_pop_to(&g_owner_a, 0));
    EXPECT(dil::stack_depth(&g_owner_a) == 1);
    EXPECT(dil::stack_top(&g_owner_a) == &p0);
    EXPECT2(activated == 1, "the page uncovered hears it once");

    // A view that goes away from its own page's hook mid-pop.
    dil::ItemContainer box2;
    dil::Rectangle     q0, q1;
    box2.add(&q0);
    box2.add(&q1);
    dil::stack_init(&g_owner_b, box2, &q0);
    dil::stack_push(&g_owner_b, &q1);
    dil::StackPageHook gone;
    gone.attach(&q1, dil::StackRemoved, [](void*) { dil::stack_drop(&g_owner_b); }, nullptr);
    EXPECT(dil::stack_pop_to(&g_owner_b, 0));
    EXPECT2(dil::stack_depth(&g_owner_b) == 0, "a view dropped mid-pop starts again empty");

    dil::stack_drop(&g_owner_a);
    dil::stack_drop(&g_owner_b);
    for (int& o : g_others)
        dil::stack_drop(&o);
}
