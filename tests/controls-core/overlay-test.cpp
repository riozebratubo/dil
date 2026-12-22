// Drives v10 stage 4's screen, tests\controls-core\overlay-test.dil, frame by frame,
// under either style.
//
//   tests\controls-core\screen-test.ps1 -Name overlay-test [-Style simple]
//
// No window and no GL. Scale is 1, so a dp is a px. Frames are 16 ms apart.
#include "overlay-test.dil.h"
#include "theme.dil.h"

#include "dil/runtime/dil_popup.h"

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

const float kDt   = 0.016f;
double      g_now = 0.0;
const dil::Rect kRegion{ 0.0f, 0.0f, 400.0f, 800.0f };

template <class C>
void frame(C& s)
{
    g_now += kDt;
    dil::set_frame_time(kDt, g_now);
    dil::Frame f = dil::begin_region(kRegion, 1.0f);
    s.build(f.ctx);
    dil::end(f);
}

template <class C>
void frames(C& s, int n)
{
    for (int i = 0; i < n; ++i)
        frame(s);
}

template <class C>
void at(C& s, float x, float y, bool down)
{
    if (down)
        dil::input::press(1, x, y, g_now);
    else
        dil::input::release(1, x, y, g_now);
    frames(s, 2);
}

template <class C>
void tap_at(C& s, float x, float y)
{
    at(s, x, y, true);
    at(s, x, y, false);
}

template <class C>
void tap(C& s, const dil::Item* it, float fx = 0.5f, float fy = 0.5f)
{
    const dil::Rect r = it->frame;
    tap_at(s, r.x + r.w * fx, r.y + r.h * fy);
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

// A function of a component, called the way a handler would.
template <class C, class F>
void call(C& s, F&& f)
{
    dil::Frame fr = dil::begin_region(kRegion, 1.0f);
    f(fr.ctx);
    dil::end(fr);
    frames(s, 2);
}

void popup()
{
    ui::OverlayTest s;
    frames(s, 4);

    ui::Popup& sheet = s.sheet();
    check(!sheet.opened(), "a Popup starts closed");

    // Nothing of it is drawn, and it takes no room in the column it is
    // written in: the button under it sits right below the one above it.
    const dil::Rect opener = s.opener().root().frame;
    const dil::Rect tail   = s.tail().root().frame;
    check(tail.y < opener.y + opener.h + 20.0f,
          "and takes no room in the layout it is written in");

    tap(s, &s.opener().root());
    check(sheet.opened(), "the button opens it");
    same(std::to_string(s.opens()), "1", "and onOpenedChanged ran");

    // It is drawn over the screen, in the middle of it, at the width it asked
    // for -- not where the column would have put it.
    const dil::Popup& p = dil::popup_for(&sheet);
    const dil::Rect   r = p.frame();
    check(r.w > 190.0f && r.w < 210.0f, "it is as wide as it asked to be");
    check(r.h > 0.0f, "and as tall as what is in it");
    check(r.x > kRegion.x + 40.0f && r.x + r.w < kRegion.x + kRegion.w - 40.0f,
          "centred across the screen");
    check(r.y > kRegion.y + 100.0f, "and down the middle of it");

    // A press on a button under a modal popup closes the popup and reaches
    // nothing else: the button's own handler would have counted in hundreds.
    tap(s, &s.tail().root());
    check(!sheet.opened(), "a press outside closes it");
    same(std::to_string(s.closes()), "1", "which is a change of its own");
    check(s.closes() < 100, "and what was under it did not hear the press");

    // A press inside it is the popup's.
    tap(s, &s.opener().root());
    check(sheet.opened(), "it opens again");
    tap(s, &s.sheetClose().root());
    check(!sheet.opened(), "a button inside it closes it");
    same(std::to_string(s.closes()), "2", "and that is a change too");
    same(std::to_string(s.opens()), "2", "with as many opens as closes");
}

// A drag from one point to another, in the screen's own pixels.
template <class C>
void drag_at(C& s, float x0, float y0, float x1, float y1, int steps = 6)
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
    frames(s, 3);
}

void drawer()
{
    ui::OverlayTest s;
    frames(s, 4);

    ui::Drawer& menu = s.menu();
    check(menu.position() < 0.01f, "a Drawer starts shut");
    check(!menu.opened(), "and says so");

    // A drag from the left edge brings it in, and letting go past halfway
    // finishes the job.
    drag_at(s, kRegion.x + 4.0f, kRegion.y + 300.0f, kRegion.x + 120.0f, kRegion.y + 300.0f);
    frames(s, 30);
    check(menu.opened(), "a drag from the edge opens it");

    // What is in it is tappable where the panel now is.
    tap_at(s, kRegion.x + 60.0f, kRegion.y + 30.0f);
    same(std::to_string(s.picks()), "1", "a row inside it clicks");
    frames(s, 30);
    check(menu.position() < 0.01f, "and closing it puts it away");

    // open() and a press on the dimmed part.
    call(s, [&](const dil::Ctx& c) { menu.fn_open(c); });
    frames(s, 30);
    check(menu.opened(), "open() brings it in");
    tap_at(s, kRegion.x + kRegion.w - 20.0f, kRegion.y + 400.0f);
    frames(s, 30);
    check(menu.position() < 0.01f, "a press on what it dims closes it");
    same(std::to_string(s.closes()), "0", "and nothing under it heard that press");

    // A short drag springs back.
    drag_at(s, kRegion.x + 4.0f, kRegion.y + 300.0f, kRegion.x + 30.0f, kRegion.y + 300.0f);
    frames(s, 30);
    check(menu.position() < 0.01f, "a short drag springs back");
}

void menu()
{
    ui::OverlayTest s;
    frames(s, 4);

    ui::Menu& m = s.moreMenu();
    check(!m.opened(), "a Menu starts closed");

    tap(s, &s.more().root());
    check(m.opened(), "the button it is written in opens it");

    // Under that button, and as wide as it asked to be -- not as wide as the
    // button, which is what a combo box's list would be.
    const dil::Popup& p = dil::popup_for(&m);
    const dil::Rect   r = p.frame();
    const dil::Rect   b = s.more().root().frame;
    check(r.y >= b.y + b.h - 1.0f, "and puts it under it");
    check(r.w > 170.0f && r.w < 190.0f, "at the width it asked for");

    // Picking a row does what it says and closes the menu.
    tap_at(s, r.x + r.w * 0.5f, r.y + 4.0f + 8.0f);
    same(std::to_string(s.picks()), "1", "picking a row triggers it");
    check(!m.opened(), "and closes the menu");

    // A checkable row keeps its mark.
    call(s, [&](const dil::Ctx& c) { m.fn_open(c); });
    const dil::Rect r2 = dil::popup_for(&m).frame();
    tap_at(s, r2.x + r2.w * 0.5f, r2.y + r2.h - 32.0f);   // the last row, inside the padding
    check(s.wrapped(), "a checkable row checks");
    check(!m.opened(), "and closes the menu too");

    // A press anywhere else closes it without picking.
    call(s, [&](const dil::Ctx& c) { m.fn_open(c); });
    check(m.opened(), "it opens again");
    // Away from the edge, where a drawer's drag strip would take it.
    tap_at(s, kRegion.x + kRegion.w * 0.5f, kRegion.y + kRegion.h - 4.0f);
    check(!m.opened(), "a press elsewhere closes it");
    same(std::to_string(s.picks()), "1", "and picks nothing");
}

void dialog()
{
    ui::OverlayTest s;
    frames(s, 4);

    ui::Dialog& ask = s.ask();
    check(!ask.opened(), "a Dialog starts closed");

    tap(s, &s.asker().root());
    check(ask.opened(), "the button opens it");

    // Its title is over what it holds and its buttons are under it, inside
    // one rectangle in the middle of the screen.
    const dil::Rect r = dil::popup_for(&ask).frame();
    check(r.h > 100.0f, "with room for the title, the text and the buttons (h " +
                        std::to_string((int)r.h) + ")");
    check(r.y > kRegion.y + 100.0f, "in the middle of the screen");

    // Its buttons: the footer is the last of the three rows in the box, and
    // holds the spacer, the rejecting button and the accepting one.
    const dil::Item* box    = kid(&ask.root(), 1);
    const dil::Item* footer = kid(box, kids(box).size() - 1);
    const dil::Item* reject = kid(footer, 1);
    const dil::Item* accept = kid(footer, 2);
    check(accept != nullptr && reject != nullptr, "with a button at each end of its footer");
    check(accept && reject && accept->frame.x > reject->frame.x,
          "the accepting one at the right-hand end");

    tap(s, accept);
    same(std::to_string(s.removed()), "1", "the last button accepts");
    check(!ask.opened(), "and closes it");

    tap(s, &s.asker().root());
    check(ask.opened(), "it opens again");

    // A press inside it that lands on nothing -- the gap beside its buttons --
    // leaves it up: only a press outside closes it.
    tap(s, footer, 0.1f, 0.5f);
    check(ask.opened(), "a press on its own padding leaves it up");

    tap(s, reject);
    same(std::to_string(s.kept()), "1", "the one beside it rejects");
    check(!ask.opened(), "and closes it as well");
}

void tooltip()
{
    ui::OverlayTest s;
    frames(s, 4);

    ui::ToolTip& tip = s.tip();
    check(!tip.opened(), "a ToolTip is not up to begin with");

    call(s, [&](const dil::Ctx& c) { tip.fn_show(c, "\u0001", -1.0f); });   // show(): its defaults, "the words it has" and its own timeout
    check(tip.opened(), "show() puts it up");

    // Beside the button it is written in, as wide as what it says rather than
    // as wide as the button.
    const dil::Rect r = dil::popup_for(&tip).frame();
    const dil::Rect b = s.more().root().frame;
    check(r.h > 0.0f && r.w > 0.0f, "with a rectangle of its own");
    check(r.y + r.h <= b.y + 1.0f, "above the control it is about, as the tips are");

    call(s, [&](const dil::Ctx& c) { tip.fn_hide(c); });
    check(!tip.opened(), "hide() takes it away");

    // It goes by itself once its timeout has run.
    tip.set_timeout(100.0f);
    call(s, [&](const dil::Ctx& c) { tip.fn_show(c, "\u0001", -1.0f); });   // show(): its defaults, "the words it has" and its own timeout
    check(tip.opened(), "it is up again");
    frames(s, 12);   // 190 ms
    check(!tip.opened(), "and goes by itself after its timeout");
}

} // namespace

int main()
{
    popup();
    drawer();
    menu();
    dialog();
    tooltip();
    printf("%d of %d checks passed\n", checks - failures, checks);
    return failures ? 1 : 0;
}
