// Drives v10 stage 5's screen, tests\controls-core\nav-test.dil, frame by frame,
// under either style.
//
//   tests\controls-core\screen-test.ps1 -Name nav-test [-Style simple]
//
// No window and no GL. Scale is 1, so a dp is a px. Frames are 16 ms apart.
#include "nav-test.dil.h"
#include "theme.dil.h"

#include "dil/runtime/dil_keycodes.h"

#include <stdio.h>
#include <math.h>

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

void near(float got, float want, float tol, const std::string& what)
{
    ++checks;
    if (fabsf(got - want) > tol)
    {
        ++failures;
        printf("FAIL %s (got %.1f, want %.1f)\n", what.c_str(), got, want);
    }
}

const float kDt   = 0.016f;
double      g_now = 0.0;
const dil::Rect kRegion{ 0.0f, 0.0f, 400.0f, 1000.0f };

void frame(ui::NavTest& s)
{
    g_now += kDt;
    dil::set_frame_time(kDt, g_now);
    dil::Frame f = dil::begin_region(kRegion, 1.0f);
    s.build(f.ctx);
    dil::end(f);
}

void frames(ui::NavTest& s, int n)
{
    for (int i = 0; i < n; ++i)
        frame(s);
}

void at(ui::NavTest& s, float x, float y, bool down)
{
    if (down)
        dil::input::press(1, x, y, g_now);
    else
        dil::input::release(1, x, y, g_now);
    frames(s, 2);
}

void tap_at(ui::NavTest& s, float x, float y)
{
    at(s, x, y, true);
    at(s, x, y, false);
}

void tap(ui::NavTest& s, const dil::Item* it, float fx = 0.5f, float fy = 0.5f)
{
    const dil::Rect r = it->frame;
    tap_at(s, r.x + r.w * fx, r.y + r.h * fy);
}

// A drag along one axis, in steps, so a Flickable sees a real gesture.
void drag(ui::NavTest& s, float x0, float y0, float x1, float y1, int steps = 8)
{
    dil::input::press(1, x0, y0, g_now);
    frames(s, 2);
    for (int i = 1; i <= steps; ++i)
    {
        const float t = (float)i / (float)steps;
        dil::input::move(1, x0 + (x1 - x0) * t, y0 + (y1 - y0) * t, g_now);
        frames(s, 1);
    }
    dil::input::release(1, x1, y1, g_now);
    frames(s, 2);
}

// A key, both halves: Android acts on the release, and DIL takes both.
void key(ui::NavTest& s, int code)
{
    dil::input::key(true, code, 0, nullptr, false, g_now);
    frames(s, 2);
    dil::input::key(false, code, 0, nullptr, false, g_now);
    frames(s, 2);
}

const std::vector<dil::Item*>& kids(const dil::Item* it)
{
    static const std::vector<dil::Item*> none;
    const std::vector<dil::Item*>* k = it ? it->child_list() : nullptr;
    return k ? *k : none;
}

dil::Item* kid(const dil::Item* it, size_t i)
{
    const auto& k = kids(it);
    return i < k.size() ? k[i] : nullptr;
}

// ---- the window, its bars and its page ------------------------------------

void window_bars()
{
    ui::NavTest s;
    frames(s, 6);

    const dil::Rect win  = s.win().root().frame;
    const dil::Rect head = s.topBar().root().frame;
    const dil::Rect foot = s.bar().root().frame;

    near(win.w, 400.0f, 0.5f, "an ApplicationWindow fills the width it is given");
    near(win.h, 380.0f, 0.5f, "and takes the height it was given");
    near(head.y, win.y, 0.5f, "its header is at the top");
    near(head.w, 400.0f, 0.5f, "as wide as the window");
    near(head.h, (float)ui::Theme::toolBarHeight(), 0.5f, "a ToolBar is the theme's height");
    near(foot.y + foot.h, win.y + win.h, 0.5f, "its footer is at the bottom");
    near(foot.h, (float)ui::Theme::tabHeight(), 0.5f, "a TabBar is the theme's tab height");

    // The page between them: as wide as the window, and exactly the room the
    // two bars leave.
    const dil::Rect page = s.home().root().frame;
    near(page.y, head.y + head.h, 0.5f, "the page starts under the header");
    near(page.h, win.h - head.h - foot.h, 0.5f, "and ends where the footer starts");

    // A Page's own header, inside the page.
    const dil::Rect inner = s.homeBar().root().frame;
    near(inner.y, page.y, 0.5f, "a Page's header sits at the top of the page");
    near(inner.w, page.w, 0.5f, "and fills its width");

    // What is written in the toolbar is laid out in a row: the button first,
    // the title after it, and the title takes what is left.
    const dil::Rect menu  = s.menuButton().root().frame;
    const dil::Rect title = s.topTitle().root().frame;
    check(menu.x < title.x, "a ToolBar lays what is in it out in a row");
    check(title.w > 200.0f, "and a stretching label takes what is left");
    check(menu.y >= head.y - 0.5f && menu.y + menu.h <= head.y + head.h + 0.5f,
          "and nothing in it sticks out of the bar");
}

// ---- TabBar and TabButton -------------------------------------------------

void tabs()
{
    ui::NavTest s;
    frames(s, 6);

    check(s.bar().count() == 3, "a TabBar counts the tabs written inside it");

    const dil::Rect a = s.tabAll().root().frame;
    const dil::Rect b = s.tabUnread().root().frame;
    const dil::Rect c = s.tabDone().root().frame;
    near(a.w, 400.0f / 3.0f, 1.0f, "every tab is the same width");
    near(b.w, 400.0f / 3.0f, 1.0f, "every tab is the same width (2)");
    near(c.w, 400.0f / 3.0f, 1.0f, "every tab is the same width (3)");
    near(b.x, a.x + a.w, 1.0f, "and they run across the bar");
    near(c.x, b.x + b.w, 1.0f, "and they run across the bar (2)");
    near(a.h, (float)ui::Theme::tabHeight(), 0.5f, "a tab is as tall as the bar");

    check(s.tabAll().checked(), "the first tab is the one the bar starts on");
    check(!s.tabUnread().checked(), "and the others are not");

    // The line under the current tab: as wide as a tab, at its left edge.
    const dil::Item* line = s.bar().root().child_list()->back();
    near(line->frame.w, a.w, 1.0f, "the line under the tabs is one tab wide");
    near(line->frame.x, a.x, 1.0f, "and starts where the current tab does");

    // Tapping the third tab moves the bar, checks that tab and unchecks the
    // one that was on.
    tap(s, &s.tabDone().root());
    frames(s, 20);
    check(s.bar().currentIndex() == 2, "tapping a tab moves the bar's currentIndex");
    check(s.tabDone().checked(), "the tapped tab is checked");
    check(!s.tabAll().checked(), "and the tab that was on is not");
    check(s.tabTaps() == 1, "a tab's own onClicked ran");
    near(line->frame.x, c.x, 2.0f, "the line has moved under it");

    // Writing the index the other way round -- what a binding to a SwipeView
    // does -- checks the tab it names.
    s.bar().set_currentIndex(1);
    frames(s, 20);
    check(s.tabUnread().checked(), "writing currentIndex checks that tab");
    check(!s.tabDone().checked(), "and unchecks the one before");
}

// ---- StackView ------------------------------------------------------------

void stack()
{
    ui::NavTest s;
    frames(s, 6);

    check(s.stack().depth() == 1, "a StackView starts with its initialItem alone");
    check(s.homeActivated() == 1, "StackView.onActivated runs for the initial page");
    check(s.detailActivated() == 0, "and not for a page nobody pushed");
    check(s.home().root().visible, "the page it starts on is shown");
    check(!s.detail().root().visible, "and the pages under nobody are not");
    check(!s.other().root().visible, "and the pages under nobody are not (2)");

    const dil::Rect box = s.stack().root().frame;
    near(s.home().root().frame.w, box.w, 0.5f, "a page is as wide as the view");
    near(s.home().root().frame.h, box.h, 0.5f, "and as tall");

    // Pushing: the new page comes in from the trailing edge, over the one it
    // was pushed onto, and both are drawn while it moves.
    tap(s, &s.toDetail().root());
    frame(s);
    check(s.stack().depth() == 2, "pushing a page puts it on the stack");
    check(s.pushes() == 1, "and the button's own handler ran");
    check(s.detailActivated() == 1, "StackView.onActivated runs for the pushed page");
    check(s.stack().busy(), "the transition is running");
    check(s.detail().root().visible && s.home().root().visible,
          "both pages are drawn while it slides");
    check(s.detail().root().x > 10.0f, "the new page starts off to the side");

    frames(s, 40);
    check(!s.stack().busy(), "the transition ends");
    near(s.detail().root().x, 0.0f, 0.5f, "and leaves the new page over the view");
    check(!s.home().root().visible, "the page below is no longer drawn");

    // The back key pops it, and the app keeps the key.
    key(s, dil::keys::Key_Back);
    frames(s, 40);
    check(s.stack().depth() == 1, "the back key pops a StackView");
    check(s.detailDeactivated() == 1 && s.detailRemoved() == 1,
          "a popped page hears StackView.onDeactivated and onRemoved");
    check(s.homeActivated() == 2, "and the page it uncovers onActivated");
    check(s.home().root().visible, "and the page below is shown again");
    near(s.home().root().x, 0.0f, 0.5f, "in its place");
    check(!s.detail().root().visible, "and the page that left is gone");

    // Popping the last page does nothing: there is always one.
    key(s, dil::keys::Key_Back);
    frames(s, 10);
    check(s.stack().depth() == 1, "the first page is never popped");

    // replace() swaps the top page for another, leaving the depth alone.
    tap(s, &s.toDetail().root());
    frames(s, 40);
    tap(s, &s.swapButton().root());
    frames(s, 40);
    check(s.stack().depth() == 2, "replace() leaves the depth where it was");
    check(s.detailActivated() == 2 && s.detailRemoved() == 2,
          "a replaced page hears onRemoved too");
    check(s.other().root().visible, "and shows the page it was given");
    check(!s.detail().root().visible, "and not the one it took off");
    near(s.other().root().x, 0.0f, 0.5f, "over the view");

    // Back from there goes to the page underneath, which is the first one.
    key(s, dil::keys::Key_Back);
    frames(s, 40);
    check(s.stack().depth() == 1, "and back from a replaced page goes below it");
    check(s.home().root().visible, "to the first page");
}

// ---- a page moved between two StackViews ----------------------------------

void stack_move()
{
    ui::NavTest s;
    frames(s, 6);

    tap(s, &s.toDetail().root());
    frames(s, 40);
    check(s.stack().depth() == 2, "the page is pushed on the first stack");
    const int removed = s.detailRemoved();

    // Pushed on the other stack: it leaves the first, which shows what was
    // under it, and is laid out, drawn and tapped inside the second.
    tap(s, &s.moveButton().root());
    frames(s, 4);
    check(s.stack().depth() == 1, "a page pushed on another stack leaves this one");
    check(s.side().depth() == 2, "and is on the other");
    check(s.detailAtSide() == 1 && s.detailAtStack() == -1, "indexOf says where it is");
    check(s.detailRemoved() == removed + 1, "the stack it left says onRemoved");
    check(s.home().root().visible, "the first stack shows its page again");
    check(s.detail().root().visible, "the moved page is shown");
    const dil::Rect side = s.side().root().frame;
    near(s.detail().root().frame.y, side.y, 0.5f, "inside the other stack");
    near(s.detail().root().frame.h, side.h, 0.5f, "at its size");
    check(!s.sideHome().root().visible, "over that stack's own page");

    // And back again, by a button on the moved page itself.
    tap(s, &s.moveBackButton().root());
    frames(s, 4);
    check(s.side().depth() == 1 && s.stack().depth() == 2, "it moves back");
    check(s.sideHome().root().visible, "the other stack shows its own page again");
    const dil::Rect box = s.stack().root().frame;
    near(s.detail().root().frame.y, box.y, 0.5f, "inside the first stack again");

    // The back key pops it from where it is now.
    key(s, dil::keys::Key_Back);
    frames(s, 40);
    check(s.stack().depth() == 1, "and the back key pops it there");
}

// ---- SwipeView and PageIndicator ------------------------------------------

void pager()
{
    ui::NavTest s;
    frames(s, 8);

    check(s.pager().count() == 3, "a SwipeView counts the pages written inside it");

    const dil::Rect box = s.pager().root().frame;
    near(box.w, 400.0f, 0.5f, "it fills the width it is given");
    near(box.h, 160.0f, 0.5f, "and takes the height it was given");
    near(s.p0().root().frame.w, box.w, 0.5f, "each page is as wide as the view");
    near(s.p1().root().frame.w, box.w, 0.5f, "each page is as wide as the view (2)");
    near(s.p1().root().frame.x - s.p0().root().frame.x, box.w, 0.5f,
         "and they sit side by side");
    near(s.p0().root().frame.x, box.x, 0.5f, "with the first one in view");

    // The dots: one per page, the first one filled in.
    check(s.dots().count() == 3, "a PageIndicator takes its count from the view");
    check(s.dots().currentIndex() == 0, "and starts where the view is");

    // A drag across it moves to the next page. Slowly enough that its
    // velocity stays under the flick threshold: this is testing where the
    // drag lands, not the extra page a fast flick is owed on top of that.
    drag(s, box.x + box.w - 40.0f, box.y + box.h * 0.5f, box.x + 40.0f, box.y + box.h * 0.5f, 40);
    // Settling goes on from where the finger left the page -- 80 px short of
    // the view's edge -- rather than jumping back to the page the drag began
    // on and playing the whole slide again (the bug an app's first device
    // run showed, 2026-09-24).
    float farthest = 0.0f;
    for (int i = 0; i < 40; ++i)
    {
        frames(s, 1);
        farthest = std::max(farthest, s.p1().root().frame.x - box.x);
    }
    check(farthest < box.w * 0.5f, "and settles from where the finger left it, not from the start");
    check(s.pager().currentIndex() == 1, "dragging across a SwipeView turns the page");
    near(s.p1().root().frame.x, box.x, 1.5f, "and settles it over the view");
    check(s.dots().currentIndex() == 1, "and the dots follow");

    // A short drag that does not get halfway springs back.
    drag(s, box.x + box.w - 40.0f, box.y + box.h * 0.5f, box.x + box.w - 70.0f,
         box.y + box.h * 0.5f);
    frames(s, 40);
    check(s.pager().currentIndex() == 1, "a nudge that gets nowhere springs back");
    near(s.p1().root().frame.x, box.x, 1.5f, "onto the page it was on");

    // Tapping the third dot goes there.
    const dil::Item* row = kid(&s.dots().root(), 0);
    const dil::Item* third = kid(row, 2);
    check(third != nullptr, "the third dot is there to tap");
    if (third)
    {
        tap(s, third);
        frames(s, 40);
        check(s.dots().currentIndex() == 2, "tapping a dot goes to that page");
        check(s.pager().currentIndex() == 2, "and the view is on it");
        near(s.p2().root().frame.x, box.x, 1.5f, "with that page over the view");
    }
}

// ---- SplitView ------------------------------------------------------------

void split()
{
    ui::NavTest s;
    frames(s, 8);

    check(s.split().count() == 2, "a SplitView counts its panes");

    const float handle = (float)ui::Theme::splitHandleWidth();
    const dil::Rect box = s.split().root().frame;
    const dil::Rect a   = s.left().root().frame;
    const dil::Rect b   = s.right().root().frame;

    near(a.w, 120.0f, 1.0f, "a pane gets the room its implicitWidth asks for");
    near(b.w, box.w - 120.0f - handle, 1.0f, "and the one that asks for nothing takes the rest");
    near(a.x, box.x, 0.5f, "the first pane is at the start");
    near(b.x, box.x + a.w + handle, 1.0f, "and the second after the handle");
    near(a.h, box.h, 0.5f, "a pane is as tall as the view");

    // The handle sits in the gap between them.
    const dil::Item* bars = kid(&s.split().root(), 1);
    const dil::Item* grip = kid(bars, 0);
    check(grip != nullptr, "there is one handle between two panes");
    if (!grip)
        return;
    near(grip->frame.x, box.x + a.w, 1.0f, "the handle is in the gap");
    near(grip->frame.w, handle, 0.5f, "and is the theme's width");

    // Dragging it gives the first pane room and takes it from the second.
    const float y = grip->frame.y + grip->frame.h * 0.5f;
    drag(s, grip->frame.x + handle * 0.5f, y, grip->frame.x + handle * 0.5f + 60.0f, y);
    frames(s, 4);
    near(s.left().root().frame.w, 180.0f, 6.0f, "dragging the handle resizes the panes");
    near(s.right().root().frame.w, box.w - s.left().root().frame.w - handle, 1.5f,
         "and what one takes the other gives up");
    near(s.right().root().frame.x, box.x + s.left().root().frame.w + handle, 1.5f,
         "and the handle takes the pane with it");

    // And it stops at the first pane's minimum.
    const dil::Item* again = kid(bars, 0);
    const float x = again->frame.x + handle * 0.5f;
    drag(s, x, y, x - 300.0f, y);
    frames(s, 4);
    near(s.left().root().frame.w, 60.0f, 1.0f, "a pane is never dragged below its minWidth");
}

} // namespace

int main()
{
#ifdef DIL_STYLE_SIMPLE
    printf("style: simple\n");
#else
    printf("style: material\n");
#endif

    window_bars();
    tabs();
    stack();
    stack_move();
    pager();
    split();

    printf("%d of %d checks passed\n", checks - failures, checks);
    return failures == 0 ? 0 : 1;
}
