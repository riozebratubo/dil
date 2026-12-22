// Drives v8 stage 3's test screen, tests\runtime-anim-states\states-test.dil, frame by frame,
// and checks what the states and transitions say should happen.
//
//   tests\runtime-anim-states\states-test.ps1
//
// No window and no GL: the frame helpers and the renderer run, and nothing is
// drawn. Scale is 1, so a dp is a px. Frames are 10 ms apart.
#include "states-test.dil.h"

#include <math.h>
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

void near(double got, double want, double tol, const std::string& what)
{
    char buf[64];
    snprintf(buf, sizeof(buf), " (got %.4f, want %.4f)", got, want);
    check(fabs(got - want) <= tol, what + buf);
}

const float  kDt   = 0.010f;
double       g_now = 0.0;
int          g_frames = 0;

template <class C>
void frame(C& comp)
{
    g_now += kDt;
    ++g_frames;
    dil::set_frame_time(kDt, g_now);
    dil::Frame f = dil::begin_region(dil::Rect{ 0.0f, 0.0f, 400.0f, 800.0f }, 1.0f);
    comp.build(f.ctx);
    dil::end(f);
}

template <class C>
void frames(C& comp, int n)
{
    for (int i = 0; i < n; ++i)
        frame(comp);
}

// A tap on the n-th button along the bottom: down in one frame, up in the next.
template <class C>
void tap(C& comp, int n)
{
    const float x = 20.0f + 50.0f * (float)n;
    dil::input::press(1, x, 720.0f, g_now);
    frame(comp);
    dil::input::release(1, x, 720.0f, g_now);
    frame(comp);
}

// The root's children, in the order the .dil wrote them. Taken once, before a
// ParentChange moves chip and pin out of the root's list.
struct View
{
    dil::Item* band, *slab, *card, *tag, *dock, *chip, *pin, *other;
};

View g_view{};

View view(ui::StatesTest& s)
{
    if (g_view.band)
        return g_view;
    const std::vector<dil::Item*>& k = *s.root().child_list();
    // Seven buttons, then the rest.
    View v{};
    v.band  = k[7];
    v.slab  = k[8];
    v.card  = k[9];
    v.tag   = k[10];
    v.dock  = k[11];
    v.chip  = k[12];
    v.pin   = k[13];
    v.other = k[14];
    g_view  = v;
    return v;
}

dil::Rectangle& rect(dil::Item* it) { return *static_cast<dil::Rectangle*>(it); }

// Everything the states can change, as numbers.
struct Snapshot
{
    float  band_x, band_w, band_h, band_opacity;
    uint32_t band_color;
    float  slab_w;
    float  card_level;
    float  tag_x;
    float  chip_x, chip_y, pin_x, pin_y;
    bool   chip_home, pin_home;
    bool   other_visible;
    float  other_opacity;
    float  glow;
};

Snapshot take(ui::StatesTest& s)
{
    const View v = view(s);
    Snapshot n{};
    n.band_x        = v.band->frame.x;
    n.band_w        = v.band->frame.w;
    n.band_h        = v.band->frame.h;
    n.band_opacity  = v.band->opacity;
    n.band_color    = rect(v.band).color.v;
    n.slab_w        = v.slab->frame.w;
    n.card_level    = s.card().level();
    n.tag_x         = v.tag->frame.x;
    n.chip_x        = v.chip->frame.x;
    n.chip_y        = v.chip->frame.y;
    n.pin_x         = v.pin->frame.x;
    n.pin_y         = v.pin->frame.y;
    n.chip_home     = v.chip->parent == &s.root();
    n.pin_home      = v.pin->parent == &s.root();
    n.other_visible = v.other->visible;
    n.other_opacity = v.other->opacity;
    n.glow          = s.glow();
    return n;
}

void same(const Snapshot& a, const Snapshot& b, const std::string& when, bool skip_slab)
{
    check(a.band_x == b.band_x && a.band_w == b.band_w && a.band_h == b.band_h,
          when + ": band is where and as big as it was");
    check(a.band_opacity == b.band_opacity && a.band_color == b.band_color,
          when + ": band's opacity and colour are what they were");
    if (!skip_slab)
        check(a.slab_w == b.slab_w, when + ": slab is as wide as it was");
    check(a.card_level == b.card_level, when + ": card.level is what it was");
    check(a.tag_x == b.tag_x, when + ": tag is anchored where it was");
    check(a.chip_x == b.chip_x && a.chip_y == b.chip_y && a.chip_home == b.chip_home,
          when + ": chip is back in its parent, where it was");
    check(a.pin_x == b.pin_x && a.pin_y == b.pin_y && a.pin_home == b.pin_home,
          when + ": pin is back in its parent, where it was");
    check(a.other_visible == b.other_visible && a.other_opacity == b.other_opacity,
          when + ": other is as visible as it was");
    check(a.glow == b.glow, when + ": glow is what it was");
}

double in_cubic(double t) { return t * t * t; }

// Premultiplied, as dil::premul_join() makes it.
uint32_t mix(uint32_t a, uint32_t b, double k)
{
    float fa[4], fb[4], v[4];
    dil::premul_split(dil::Color(a), fa);
    dil::premul_split(dil::Color(b), fb);
    for (int i = 0; i < 4; ++i)
        v[i] = fa[i] + (fb[i] - fa[i]) * (float)k;
    return dil::premul_join(v).v;
}

const uint32_t kDark   = dil::Color::rgba(0x20, 0x20, 0x20, 0xFF).v;
const uint32_t kPurple = dil::Color::rgba(0x7a, 0x5a, 0xf0, 0xFF).v;

// Runs frames until the state is `want`, and says how many that took.
template <class C, class E>
int until(C& s, E want, int limit = 10)
{
    for (int i = 0; i < limit; ++i)
    {
        if (s.state() == want)
            return i;
        frame(s);
    }
    return -1;
}

void round_trip()
{
    ui::StatesTest s;
    frames(s, 3);
    const Snapshot base = take(s);
    check(s.state() == ui::StatesTestState::base, "it starts in the base state");
    near(base.band_w, 50, 1e-4, "band starts 50 wide");
    near(base.tag_x, 0, 1e-4, "tag starts on the left");
    near(base.chip_x, 20, 1e-4, "chip starts at 20");
    check(base.other_visible, "other starts visible");
    check(s.entered() == 0 && s.counted() == 0, "no script has run");

    // ---- base -> open: forwards ---------------------------------------------
    dil::input::press(1, 20.0f, 720.0f, g_now);
    frame(s);
    dil::input::release(1, 20.0f, 720.0f, g_now);
    frame(s);   // the tap lands, the state changes, the transition is started
    check(s.state() == ui::StatesTestState::open, "the tap assigns open, as a string");

    // What the transition does not move jumps in the frame the state changed.
    View v = view(s);
    near(v.band->frame.h, 120, 1e-4, "height (not animated) is the state's at once");
    near(s.glow(), 1, 1e-4, "glow (extended from lit) is the state's at once");
    near(s.card().level(), 0.5, 1e-4, "card.level, an instance's property, is the state's at once");
    near(v.tag->frame.x, 370, 1e-4, "AnchorChanges: tag follows the right edge");
    check(v.chip->parent == v.dock && v.pin->parent == v.dock, "ParentChange: chip and pin are dock's");
    near(v.chip->frame.x, 20, 1e-4, "chip kept its place on the screen (x)");
    near(v.chip->frame.y, 250, 1e-4, "chip kept its place on the screen (y)");
    near(v.pin->frame.x, 205, 1e-4, "pin went to 5,6 in dock (x)");
    near(v.pin->frame.y, 206, 1e-4, "pin went to 5,6 in dock (y)");
    check(v.other->visible, "other stays visible: the transition's PropertyAction holds it back");
    near(v.band->frame.w, 50, 1e-4, "width is only aimed at: the transition has not begun");
    check(s.entered() == 1, "the unnamed StateChangeScript ran on entry");
    check(s.counted() == 0, "\"count\" waits for the transition's ScriptAction");

    // 50 ms in: width half way along InCubic, both properties named "width".
    frames(s, 5);
    v = view(s);
    near(v.band->frame.w, 50 + 70 * in_cubic(0.5), 1e-3, "band.width, 50 ms in, along InCubic");
    near(v.slab->frame.w, 40 + 50 * in_cubic(0.5), 1e-3, "slab.width moves with it");
    check(rect(v.band).color.v == kDark, "the colour waits its turn in the sequence");

    // 150 ms in: width done, the actions ran, the colour half way.
    frames(s, 10);
    v = view(s);
    near(v.band->frame.w, 120, 1e-4, "band.width arrived");
    check(s.counted() == 1, "the ScriptAction ran \"count\" once");
    check(s.entered() == 1, "and the entry did not run it too");
    check(!v.other->visible, "the PropertyAction let other.visible go");
    check(rect(v.band).color.v == mix(kDark, kPurple, 0.5), "the colour is half way, premultiplied");
    frames(s, 10);
    check(rect(view(s).band).color.v == kPurple, "the colour arrived");

    // explicit: the height was worked out once.
    s.set_wide(200);
    frames(s, 2);
    v = view(s);
    near(v.band->frame.w, 200, 1e-4, "width follows `wide`, a binding");
    near(v.band->frame.h, 120, 1e-4, "explicit: height does not follow it");

    // ---- open -> base: the same transition, backwards -----------------------
    const int before = s.counted();
    dil::input::press(1, 70.0f, 720.0f, g_now);
    frame(s);
    dil::input::release(1, 70.0f, 720.0f, g_now);
    frame(s);
    check(s.state() == ui::StatesTestState::base, "the tap assigns \"\", the base state");
    v = view(s);
    check(v.other->visible == false, "other is held back again, going back");
    near(v.band->frame.w, 200, 1e-4, "reversed: width waits, it is last now");

    frames(s, 5);   // 50 ms: the colour first, along 1 - e(1 - t), linear here
    v = view(s);
    check(rect(v.band).color.v == mix(kPurple, kDark, 0.5), "reversed: the colour moves first");
    near(v.band->frame.w, 200, 1e-4, "reversed: the width still waits");

    frames(s, 10);  // 150 ms: the actions ran, the width half way along 1 - InCubic(1 - t)
    v = view(s);
    check(v.other->visible, "reversed: the PropertyAction let other.visible go");
    check(s.counted() == before, "base has no \"count\", so the ScriptAction runs nothing");
    near(v.band->frame.w, 200 + (50 - 200) * (1 - in_cubic(0.5)), 1e-3,
         "reversed: band.width half way along 1 - InCubic(1 - t)");

    frames(s, 10);
    Snapshot back = take(s);
    near(back.slab_w, 90, 1e-4, "restoreEntryValues: false -- slab keeps the width open gave it");
    s.set_wide(120);
    frames(s, 2);
    back = take(s);
    same(base, back, "base again", true);
    check(s.entered() == 1, "base runs no script");

    // ---- a handler's write outlasts the states -------------------------------
    tap(s, 3);   // band.width = 70
    frames(s, 2);
    near(view(s).band->frame.w, 70, 1e-4, "a handler wrote band.width");
    tap(s, 0);   // open
    frames(s, 25);
    near(view(s).band->frame.w, 120, 1e-4, "open gives band its width");
    check(s.entered() == 2 && s.counted() == 2, "entered again: both scripts, once each");
    tap(s, 1);   // base
    frames(s, 25);
    near(view(s).band->frame.w, 70, 1e-4, "leaving open goes back to what the handler wrote");

    // ---- an instance's property written by a handler -------------------------
    tap(s, 6);   // card.level = 0.75
    frames(s, 2);
    near(s.card().level(), 0.75, 1e-4, "a handler wrote card.level");
    tap(s, 0);
    frames(s, 25);
    near(s.card().level(), 0.5, 1e-4, "open sets card.level");
    tap(s, 1);
    frames(s, 25);
    near(s.card().level(), 0.75, 1e-4, "base gives back what the handler wrote, not glow");

    // ---- a StateGroup ------------------------------------------------------------
    tap(s, 4);   // mood.state = "busy"
    frames(s, 1);
    check(s.mood_state() == ui::StatesTest_moodState::busy, "the StateGroup is busy");
    near(view(s).other->opacity, 0.5, 1e-4, "busy changes other.opacity");
    tap(s, 5);
    frames(s, 1);
    check(s.mood_state() == ui::StatesTest_moodState::base, "the StateGroup is back in base");
    near(view(s).other->opacity, 1, 1e-4, "and other.opacity with it");

    // ---- `when` outranks the assigned state, which comes back after ------------
    tap(s, 0);
    frames(s, 25);
    const int entered = s.entered();
    s.set_alarm(true);
    frames(s, 1);
    check(s.state() == ui::StatesTestState::ringing, "alarm: ringing, by its `when`");
    near(view(s).band->opacity, 0.25, 1e-4, "ringing's change applies");
    frames(s, 5);
    near(view(s).band->frame.w, 120, 1e-4,
         "open -> ringing picks the reversible transition backwards; the width waits");
    check(rect(view(s).band).color.v == mix(kPurple, kDark, 0.5), "and the colour goes first");
    frames(s, 25);
    near(view(s).band->frame.w, 70, 1e-4, "ringing does not change the width: the handler's 70");
    s.set_alarm(false);
    frames(s, 1);
    check(s.state() == ui::StatesTestState::open, "the alarm over: back to the assigned open");
    frames(s, 25);
    near(view(s).band->frame.w, 120, 1e-4, "open's width again");
    check(s.entered() == entered + 1, "open was entered again, and said so");

    // ---- a state change while a transition runs --------------------------------
    tap(s, 1);   // base, backwards: colour first
    frames(s, 12);
    tap(s, 0);   // open again, mid-way
    frames(s, 30);
    Snapshot open_again = take(s);
    near(open_again.band_w, 120, 1e-4, "interrupted and sent back: width arrives");
    check(open_again.band_color == kPurple, "interrupted and sent back: colour arrives");
    check(!open_again.other_visible, "interrupted and sent back: other.visible let go");
}

void initial_state()
{
    ui::InitTest t;
    frames(t, 2);
    check(t.state() == ui::InitTestState::lit, "`state: \"lit\"` starts it in lit");
    near(t.root().child_list()->at(0)->opacity, 0.5, 1e-4, "lit's change applies from the start");
    check(t.entered() == 1, "entering it at the start runs its script once");
}

} // namespace

int main()
{
    round_trip();
    printf("ok   round trip, transitions forwards and back, groups, when, interruptions\n");
    initial_state();
    printf("ok   the state a screen starts in\n");
    printf("\n%d of %d checks passed (%d frames)\n", checks - failures, checks, g_frames);
    return failures ? 1 : 0;
}
