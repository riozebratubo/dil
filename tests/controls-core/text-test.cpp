// Drives v10 stage 3's screen, tests\controls-core\text-test.dil, frame by frame,
// under either style.
//
//   tests\controls-core\screen-test.ps1 -Name text-test [-Style simple]
//
// No window and no GL. Scale is 1, so a dp is a px. Frames are 16 ms apart.
#include "text-test.dil.h"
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
const dil::Rect kRegion{ 0.0f, 0.0f, 400.0f, 2000.0f };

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

template <class C>
void drag(C& s, const dil::Item* it, float from_x, float to_x, int per_step = 1)
{
    const dil::Rect r = it->frame;
    const float     y = r.y + r.h * 0.5f;
    dil::input::press(1, r.x + r.w * from_x, y, g_now);
    frames(s, 2);
    for (int i = 1; i <= 4; ++i)
    {
        const float t = (float)i / 4.0f;
        dil::input::move(1, r.x + r.w * (from_x + (to_x - from_x) * t), y, g_now);
        frames(s, per_step);
    }
    dil::input::release(1, r.x + r.w * to_x, y, g_now);
    frames(s, 3);
}

void text_controls()
{
    ui::TextTest s;
    frames(s, 4);

    // A TextField shows what it is given, and takes focus from a tap anywhere
    // in its box.
    s.name().set_text("Ada");
    frames(s, 2);
    same(s.name().text(), "Ada", "a TextField's text goes through to its editor");
    same(std::to_string(s.name().length()), "3", "...and so does what it reports");

    tap(s, &s.name().root(), 0.9f, 0.5f);
    check(s.name().visualFocus(), "a tap in the box gives the field focus");

    {
        dil::Frame f = dil::begin_region(kRegion, 1.0f);
        s.name().fn_clear(f.ctx);
        dil::end(f);
    }
    frames(s, 2);
    same(s.name().text(), "", "clear() empties it");

    same(s.secret().text(), "hunter2", "a second field keeps its own text");

    // An enum passed through a component: the name travels as a string and the
    // editor is told what it stands for, whenever the screen changes it.
    same(s.secret().displayText(), "hunter2", "a field shows its text as it is");
    s.set_hidden(true);
    frames(s, 2);
    check(s.secret().displayText() != "hunter2" && s.secret().displayText().size() > 0,
          "echoMode given a value hides it");
    same(s.secret().text(), "hunter2", "...without changing the text itself");
    s.set_hidden(false);
    frames(s, 2);
    same(s.secret().displayText(), "hunter2", "and back again");

    // A TextArea is the same on a TextEdit.
    s.notes().set_text("one\ntwo");
    frames(s, 2);
    same(std::to_string(s.notes().lineCount()), "2", "a TextArea counts its lines");
    check(s.notes().contentHeight() > 0.0f, "...and measures its content");
}

void combo()
{
    ui::TextTest s;
    frames(s, 4);

    ui::ComboBox& box = s.sizes();
    same(box.currentText(), "Small", "a ComboBox shows its first row");
    check(!box.opened(), "and starts closed");

    tap(s, &box.root());
    check(box.opened(), "a tap opens its list");

    // The list is drawn by the overlay, in the screen's own coordinates, under
    // the box -- and it is not a child of anything the box sits in.
    const dil::Popup& p = dil::popup_for(&box);
    const dil::Rect   r = p.frame();
    check(r.h > 0.0f, "the list has a rectangle of its own");
    check(r.y >= box.root().frame.y + box.root().frame.h, "which is under the box");
    check(r.x >= kRegion.x && r.x + r.w <= kRegion.x + kRegion.w, "and inside the screen");

    // Picking the second row.
    tap_at(s, r.x + r.w * 0.5f, r.y + 4.0f + box.rowHeight() * 1.5f);
    same(box.currentText(), "Medium", "tapping a row picks it");
    check(!box.opened(), "...and closes the list");
    same(std::to_string(s.picks()), "1", "and says activated");
    same(s.pickedText(), "Medium", "activated reads the row just picked");

    // A box whose currentIndex is bound: activated still reads the pick,
    // and the handler's write to what it is bound to keeps it there.
    ui::ComboBox& bound = s.boundSizes();
    same(bound.currentText(), "Large", "a bound ComboBox starts at its binding");
    tap(s, &bound.root());
    check(bound.opened(), "the bound box opens");
    const dil::Rect rb = dil::popup_for(&bound).frame();
    tap_at(s, rb.x + rb.w * 0.5f, rb.y + 4.0f + bound.rowHeight() * 0.5f);
    frames(s, 2);
    same(s.boundPickedText(), "Small", "activated reads the pick through a binding");
    same(bound.currentText(), "Small", "and the binding brings it back to the pick");

    // Opening again and pressing elsewhere closes it without picking.
    tap(s, &box.root());
    check(box.opened(), "it opens again");
    tap_at(s, kRegion.x + 8.0f, kRegion.y + kRegion.h - 8.0f);
    check(!box.opened(), "a press anywhere else closes it");
    same(box.currentText(), "Medium", "and picks nothing");
    same(std::to_string(s.picks()), "1", "nor says activated");
}

void delegates()
{
    ui::TextTest s;
    frames(s, 4);

    tap(s, &s.row().root());
    same(std::to_string(s.rowClicks()), "1", "an ItemDelegate clicks");

    tap(s, &s.checkRow().root());
    check(s.checkRow().checked(), "a CheckDelegate checks");
    same(std::to_string(s.rowChecks()), "1", "and says toggled");
    tap(s, &s.checkRow().root());
    check(!s.checkRow().checked(), "and unchecks");

    // A SwipeDelegate follows a drag and settles open past a third.
    drag(s, &s.swipeA().root(), 0.8f, 0.2f);
    frames(s, 20);
    check(s.swipeA().swipe_position() < -0.9f, "a swipe left opens the row");
    same(std::to_string(s.opens()), "1", "and says opened");

    // Opening another closes the first: only one row is open at a time.
    drag(s, &s.swipeB().root(), 0.8f, 0.2f);
    frames(s, 20);
    check(s.swipeB().swipe_position() < -0.9f, "the second row opens");
    check(s.swipeA().swipe_position() > -0.1f, "...and the first closes");

    // A tap on a row that is open closes it rather than clicking it
    // does; then a short, slow drag springs back. (A short fast one is a
    // flick past ItemTouchHelper's 120 dp/s escape velocity and opens the row,
    // as on Android: 4 steps of 15 frames keep this one near 20 dp/s.)
    tap(s, &s.swipeB().root());
    frames(s, 20);
    check(s.swipeB().swipe_position() > -0.1f, "a tap on an open row closes it");
    drag(s, &s.swipeB().root(), 0.5f, 0.45f, 15);
    frames(s, 20);
    check(s.swipeB().swipe_position() > -0.1f, "a short swipe springs back");
}

} // namespace

int main()
{
    text_controls();
    combo();
    delegates();
    printf("%d of %d checks passed\n", checks - failures, checks);
    return failures ? 1 : 0;
}
