// basic-test.dil driven through dil::test::Screen<T>
// instead of basic-test.cpp's hand-rolled frame()/tap()/drag(). Same screen,
// same checks, at the same scale (1.0, so a dp is a px) and frame step
// (16 ms).
//
//   .\tests\controls-core\basic-dtest.ps1
#include "basic-test.dil.h"
#include "theme.dil.h"

#include "dil/runtime/dil_focus.h"
#include "dil/runtime/dil_keycodes.h"
#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <string>
#include <vector>

using dil::test::Screen;

namespace {

dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 400.0f;
    o.height = 2000.0f;
    o.scale  = 1.0f;
    o.dt     = 0.016f;
    return o;
}

void check(bool ok, const std::string& what) { EXPECT2(ok, what); }

void same(const std::string& got, const std::string& want, const std::string& what)
{
    check(got == want, what + " (got '" + got + "', want '" + want + "')");
}

void near(float got, float want, float slack, const std::string& what)
{
    char b[96];
    snprintf(b, sizeof b, " (got %.2f, want %.2f +/- %.2f)", got, want, slack);
    check(got >= want - slack && got <= want + slack, what + b);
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

// What a SpinBox shows: the text of the field it types in, which is not a
// Text but a TextInput.
std::string typed_in(const dil::Item* it)
{
    if (!it)
        return "(none)";
    if (const dil::TextInput* t = dynamic_cast<const dil::TextInput*>(it))
        return t->text();
    for (const dil::Item* k : kids(it))
    {
        const std::string s = typed_in(k);
        if (s != "(none)")
            return s;
    }
    return "(none)";
}

const dil::Text* text_in(const dil::Item* it)
{
    if (!it)
        return nullptr;
    if (const dil::Text* t = dynamic_cast<const dil::Text*>(it))
        return t;
    for (const dil::Item* k : kids(it))
        if (const dil::Text* t = text_in(k))
            return t;
    return nullptr;
}

void tap(Screen<ui::BasicTest>& s, const dil::Item* it, float fx = 0.5f, float fy = 0.5f)
{
    const dil::Rect r = it->frame;
    s.tap(r.x + r.w * fx, r.y + r.h * fy);
}

// A press that moves, for the sliders: down at one point, along to another.
void drag(Screen<ui::BasicTest>& s, const dil::Item* it, float fx0, float fx1)
{
    const dil::Rect r = it->frame;
    s.press(1, r.x + r.w * fx0, r.y + r.h * 0.5f);
    s.move(1, r.x + r.w * fx1, r.y + r.h * 0.5f);
    s.release(1, r.x + r.w * fx1, r.y + r.h * 0.5f);
}

} // namespace

DIL_TEST(Basic, checkables)
{
    Screen<ui::BasicTest> s(opts());
    s.frames(4);

    // CheckBox.
    check(!s->box().checked(), "a CheckBox starts off");
    tap(s, &s->box().root());
    check(s->box().checked(), "a tap checks it");
    same(std::to_string(s->checks()), "1", "and says toggled");
    tap(s, &s->box().root());
    check(!s->box().checked(), "a second tap unchecks it");

    tap(s, &s->deadBox().root());
    check(!s->deadBox().checked(), "a disabled CheckBox does not check");

    // RadioButtons, exclusive because they are siblings.
    check(s->radioA().checked() && !s->radioB().checked(), "the first radio is on");
    tap(s, &s->radioB().root());
    check(s->radioB().checked(), "tapping the second turns it on");
    check(!s->radioA().checked(), "...and the first off");
    tap(s, &s->radioB().root());
    check(s->radioB().checked(), "tapping the one that is on leaves it on");

    // A ButtonGroup, over controls that are not siblings of each other's kind.
    tap(s, &s->small().root());
    check(s->small().checked(), "a group member checks");
    same(std::to_string(s->sizes().checkState()), "1", "the group says some are checked");
    tap(s, &s->large().root());
    check(s->large().checked() && !s->small().checked(), "the group keeps one checked");
    check(dil::valid(s->sizes().checkedButton()), "the group names the checked one");
    check(dil::as<ui::CheckBox>(s->sizes().checkedButton()) == &s->large(),
          "...and it is the one that was tapped");

    // Switch: `position` runs to the end rather than jumping.
    tap(s, &s->flip().root());
    check(s->flip().checked(), "a Switch toggles");
    same(std::to_string(s->switches()), "1", "and says toggled");
    check(s->flip().position() > 0.0f && s->flip().position() < 1.0f, "its position is on its way");
    s.frames(20);
    near(s->flip().position(), 1.0f, 0.01f, "and arrives");
}

DIL_TEST(Basic, values)
{
    Screen<ui::BasicTest> s(opts());
    s.frames(4);

    // Slider: a press sets the value where it landed.
    near(s->slide().value(), 50.0f, 0.01f, "the Slider starts where it was set");
    drag(s, &s->slide().root(), 0.5f, 0.9f);
    check(s->slide().value() > 70.0f, "dragging it right raises the value");
    check(s->moves() > 0, "and says moved");
    const float was = s->slide().value();
    tap(s, &s->slide().root(), 0.1f, 0.5f);
    check(s->slide().value() < was, "a tap on the left lowers it");

    // A stepped slider snaps to its step.
    drag(s, &s->stepped().root(), 0.5f, 0.66f);
    const float v = s->stepped().value();
    near(v - 2.0f * (float)(int)(v / 2.0f), 0.0f, 0.001f, "a stepped Slider lands on a step");

    // RangeSlider: the nearer handle moves, and they do not cross.
    near(s->range().first_value(), 20.0f, 0.01f, "the range starts at 20");
    drag(s, &s->range().root(), 0.2f, 0.4f);
    check(s->range().first_value() > 30.0f, "the first handle follows the finger");
    check(s->range().first_value() <= s->range().second_value(), "and does not pass the second");
    drag(s, &s->range().root(), 0.8f, 0.3f);
    check(s->range().second_value() >= s->range().first_value(), "nor the second the first");

    // Dial: pointing at the right-hand side is about three quarters along.
    // the touch Dial (controls pass 15): a tap turns nothing; the finger
    // has to go past the drag threshold first, and a move that would throw
    // the dial more than half its range is ignored (the isLargeChange) --
    // so from 0 at the bottom left the finger goes
    // up the left side and over the top to the right-hand side.
    const dil::Rect d = s->dial().root().frame;
    s.press(1, d.x + d.w * 0.05f, d.y + d.h * 0.5f);
    s.move(1, d.x + d.w * 0.2f, d.y + d.h * 0.2f);
    s.move(1, d.x + d.w * 0.5f, d.y + d.h * 0.05f);
    s.move(1, d.x + d.w * 0.8f, d.y + d.h * 0.2f);
    s.move(1, d.x + d.w * 0.95f, d.y + d.h * 0.5f);
    s.release(1, d.x + d.w * 0.95f, d.y + d.h * 0.5f);
    near(s->dial().value(), 83.0f, 6.0f, "the Dial follows where it is pointed");

    // SpinBox: the buttons step it, and it stops at its ends.
    same(std::to_string(s->spin().value()), "3", "the SpinBox starts at 3");
    dil::Item* row = kid(&s->spin().root(), 1);
    tap(s, kid(row, 2));    // the + button
    same(std::to_string(s->spin().value()), "4", "+ steps it up");
    same(std::to_string(s->spins()), "1", "and says so");
    tap(s, kid(row, 0));    // the - button
    tap(s, kid(row, 0));
    same(std::to_string(s->spin().value()), "2", "- steps it down");
    for (int i = 0; i < 4; ++i)
        tap(s, kid(row, 0));
    same(std::to_string(s->spin().value()), "0", "and stops at `from`");
    same(typed_in(&s->spin().root()), "0", "the number shown follows");
}

// Tab goes through a RangeSlider's two handles on the way forwards and on the
// way back: come to with Shift+Tab it starts on the second. It started on the
// first whichever way it was come to, and the next Shift+Tab left it.
DIL_TEST(Basic, range_slider_handles_are_stops_both_ways)
{
    Screen<ui::BasicTest> s(opts());
    s.frames(3);
    s->stepped().root().force_active_focus();
    s.frames(2);

    s.key(dil::keys::Key_Tab);
    s.frames(2);
    check(s->range().first_focused() && !s->range().second_focused(), "Tab comes to the first handle");
    s.key(dil::keys::Key_Tab);
    s.frames(2);
    check(s->range().second_focused(), "then to the second");
    s.key(dil::keys::Key_Tab);
    s.frames(2);
    check(!s->range().first_focused() && !s->range().second_focused(), "then leaves the slider");

    s.key(dil::keys::Key_Backtab, dil::keys::ShiftModifier);
    s.frames(2);
    check(s->range().second_focused() && !s->range().first_focused(), "Shift+Tab comes back to the second handle");
    const double second = s->range().second_value();
    s.key(dil::keys::Key_Left);
    s.frames(2);
    check(s->range().second_value() < second, "which is the one the arrows move");
    s.key(dil::keys::Key_Backtab, dil::keys::ShiftModifier);
    s.frames(2);
    check(s->range().first_focused(), "then to the first");
    s.key(dil::keys::Key_Backtab, dil::keys::ShiftModifier);
    s.frames(2);
    check(!s->range().first_focused() && !s->range().second_focused(), "then leaves it the way it came");
    check(dil::focus::active(s.root()) != nullptr, "for what is before it");
}

DIL_TEST(Basic, shown)
{
    Screen<ui::BasicTest> s(opts());
    s.frames(4);

    // ProgressBar: a quarter of the way. The style's track sits in the Item
    // that turns it over right to left, inside the content holder.
    const dil::Item* track = kid(kid(kid(kid(&s->bar().root(), 0), 0), 0), 0);
    const dil::Item* fill  = kid(track, 0);
    near(fill->frame.w / track->frame.w, 0.25f, 0.02f, "a ProgressBar fills to its value");
    s->bar().set_value(0.75f);
    s.frames(3);
    near(fill->frame.w / track->frame.w, 0.75f, 0.02f, "...and follows it");

    // BusyIndicator: it draws while it runs, and asks for frames only then.
    check(s->busy().root().frame.w >= 24.0f, "a BusyIndicator has a size of its own");
    s->busy().set_running(false);
    s.frames(3);
    dil::take_frame_wants();
    s.frames(2);
    const dil::FrameWants stopped = dil::take_frame_wants();
    check(!stopped.next, "a stopped BusyIndicator asks for no frames");
    s->busy().set_running(true);
    s.frames(3);
    const dil::FrameWants going = dil::take_frame_wants();
    check(going.next, "a running one does");

    // What a control's artwork is put in must not clip it: a ring's stroke
    // reaches the edge of its box, and a holder that clipped shaved it into a
    // square -- which is what it looked like on the phone.
    {
        const dil::Item* holders[] = { kid(&s->box().root(), 0),
                                       kid(&s->flip().root(), 0),
                                       kid(&s->slide().root(), 0),
                                       kid(&s->dial().root(), 0) };
        bool any_clip = false;
        for (const dil::Item* h : holders)
        {
            const dil::Item* inner = h ? kid(h, 0) : nullptr;
            const dil::ItemContainer* c = dynamic_cast<const dil::ItemContainer*>(inner ? inner : h);
            any_clip = any_clip || (c && c->clip);
        }
        check(!any_clip, "no control clips its own artwork");
    }

    // The button family.
    tap(s, &s->tool().root());
    same(std::to_string(s->toolClicks()), "1", "a ToolButton clicks");
    tap(s, &s->round().root());
    same(std::to_string(s->roundClicks()), "1", "a RoundButton clicks");
    near(s->round().root().frame.w, s->round().root().frame.h, 0.01f, "...and is square");

    // DelayButton: held long enough, it activates.
    const dil::Rect db = s->delay().root().frame;
    s.press(1, db.x + db.w * 0.5f, db.y + db.h * 0.5f);
    s.frames(20);   // 320 ms, over its 200 ms delay
    check(s->delay().progress() >= 1.0f, "a DelayButton fills up while held");
    same(std::to_string(s->delays()), "1", "and activates");
    s.release(1, db.x + db.w * 0.5f, db.y + db.h * 0.5f);

    // Label, Pane, Frame, GroupBox: each shows what was written inside it,
    // and is as tall as that plus its padding.
    same(text_in(&s->caption().root())->text, "Volume", "a Label shows its text");
    // And is as big as that text: a Label whose Text fills it has no content
    // size of its own, so it works one out -- without which a Label in a
    // column was there but nothing high.
    check(s->caption().root().frame.h > 6.0f, "and is as tall as it");
    check(s->caption().root().frame.w > 20.0f, "and as wide");
    same(text_in(&s->pane().root())->text, "in a pane", "a Pane holds what is written in it");
    check(s->pane().root().frame.h > text_in(&s->pane().root())->frame.h,
          "...with room around it");
    same(text_in(&s->frame().root())->text, "in a frame", "a Frame holds its content");
    const dil::Item* rim = kid(kid(&s->frame().root(), 0), 0);
    const dil::Panel* p = dynamic_cast<const dil::Panel*>(rim);
    check(p && p->border > 0.0f, "a Frame has a rim and a Pane does not");
    const dil::Panel* pp = dynamic_cast<const dil::Panel*>(kid(kid(&s->pane().root(), 0), 0));
    check(pp && pp->border == 0.0f, "...which is the difference between them");
    same(text_in(&s->groupBox().root())->text, "Network", "a GroupBox shows its title first");
}
