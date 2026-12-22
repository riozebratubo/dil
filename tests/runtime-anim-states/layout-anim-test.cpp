// Checks v8 stage 4's runtime on item trees built by hand, with no window:
// a Row's populate, add and move transitions (dil::ViewTransitioner),
// AnchorAnimation and ParentAnimation's `via`.
//
//   tests\runtime-anim-states\layout-anim-test.ps1
//
// Scale is 1, so a dp is a px; frames are 10 ms apart. The component's part --
// stepping at the top of a frame, laying out while something moves -- is done
// here by hand, in the order generated code does it.
#include "dil/runtime/dil_anim.h"
#include "dil/runtime/dil_view_transition.h"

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

const float kDt   = 0.010f;
double      g_now = 0.0;

dil::Frame open_frame()
{
    g_now += kDt;
    dil::set_frame_time(kDt, g_now);
    return dil::begin_region(dil::Rect{ 0.0f, 0.0f, 800.0f, 800.0f }, 1.0f);
}

void lay_out(const dil::Ctx& c, dil::Item& root, dil::Rect r)
{
    // A tree built by hand here writes fields straight, with no generated code
    // to mark what it changed (dil::relayout()): lay all of it out, as a
    // screen's layout did before it measured only what changed.
    dil::relayout_all();
    dil::Constraints con;
    con.max_w = r.w;
    con.max_h = r.h;
    root.measure(c, con);
    root.arrange(c, r);
}

double in_out_quad(double t) { return t < 0.5 ? 2 * t * t : 1 - pow(-2 * t + 2, 2) / 2; }
double in_cubic(double t)    { return t * t * t; }

dil::Rectangle* box(float w, float h)
{
    dil::Rectangle* r = new dil::Rectangle();
    r->w_mode = dil::SizeMode::Affine;
    r->w_off  = w;
    r->h_mode = dil::SizeMode::Affine;
    r->h_off  = h;
    return r;
}

// ---- a Row ------------------------------------------------------------------------

struct Seen
{
    int              index = -1;
    std::vector<int> targets;
    float            dx    = 0.0f;
};
std::vector<Seen> g_setups;

void record_setup(void*, const dil::ViewTransitionInfo& info)
{
    Seen s;
    s.index   = info.index;
    s.targets = *info.targets;
    s.dx      = info.x;
    g_setups.push_back(s);
}

struct RowScene
{
    dil::Row                row;
    std::vector<dil::Item*> kids;
    dil::ViewTransitioner   vt;

    dil::Transition      add, move, populate;
    dil::NumberAnimation add_x, move_xy, pop_opacity;
    dil::PauseAnimation  add_wait;
    dil::SequentialAnimation add_seq;

    RowScene()
    {
        row.spacing = 10.0f;
        for (int i = 0; i < 3; ++i)
        {
            kids.push_back(box(40.0f, 20.0f));
            row.add(kids.back());
        }
        row.hook = &vt;

        // add: x from 200, after a pause of ViewTransition.index * 10 ms
        add_wait.ms   = 0.0f;
        add_x.ms      = 100.0f;
        add_x.from    = 200.0f;
        add_x.has_from = true;
        add_x.set_props(&dil::ViewTransitioner::props()[dil::ViewTransitioner::X], 1, &vt);
        add_seq.add(&add_wait);
        add_seq.add(&add_x);
        add.add(&add_seq);

        // move: x and y along InOutQuad
        move_xy.ms     = 100.0f;
        move_xy.easing = dil::Easing::InOutQuad;
        move_xy.set_props(dil::ViewTransitioner::props(), 2, &vt);
        move.add(&move_xy);

        // populate: opacity from 0
        pop_opacity.ms       = 100.0f;
        pop_opacity.from     = 0.0f;
        pop_opacity.has_from = true;
        pop_opacity.set_props(&dil::ViewTransitioner::props()[dil::ViewTransitioner::Opacity], 1, &vt);
        populate.add(&pop_opacity);

        vt.trans[dil::ViewTransitioner::Add]      = &add;
        vt.trans[dil::ViewTransitioner::Move]     = &move;
        vt.trans[dil::ViewTransitioner::Populate] = &populate;
        vt.moves[dil::ViewTransitioner::Add]      = 1u << dil::ViewTransitioner::X;
        vt.moves[dil::ViewTransitioner::Move]     = (1u << dil::ViewTransitioner::X) |
                                                    (1u << dil::ViewTransitioner::Y);
        vt.moves[dil::ViewTransitioner::Populate] = 1u << dil::ViewTransitioner::Opacity;
        vt.setup     = [](void* self, const dil::ViewTransitionInfo& info) {
            static_cast<RowScene*>(self)->add_wait.ms = (float)info.index * 10.0f;
            record_setup(self, info);
        };
        vt.setup_ctx = this;
    }
    ~RowScene()
    {
        for (dil::Item* k : kids)
            delete k;
    }

    // One frame: step, then lay out (twice, when asked, as a screen may).
    void frame(int passes = 1)
    {
        dil::Frame f = open_frame();
        vt.step(kDt);
        for (int i = 0; i < passes; ++i)
            lay_out(f.ctx, row, dil::Rect{ 50.0f, 60.0f, 400.0f, 40.0f });
        row.render(f.ctx);
        dil::end(f);
    }

    float x(int i) const { return kids[(size_t)i]->frame.x - row.frame.x; }
    float painted_opacity(int i)
    {
        vt.swap();
        const float o = kids[(size_t)i]->opacity;
        vt.swap();
        return o;
    }
};

void row_transitions()
{
    RowScene s;

    // ---- populate: the first layout -------------------------------------------
    s.frame();   // elapsed 10 ms: step runs before the runs exist, so 0 here
    check(s.vt.running(), "populate: every child is on its way");
    near(s.painted_opacity(0), 0.0, 1e-5, "populate: opacity starts at `from`");
    near(s.kids[0]->opacity, 1.0, 0.0, "populate: the item's own opacity is untouched");
    near(s.x(1), 50.0, 1e-4, "populate moves no x: the child is where the row puts it");
    for (int i = 0; i < 5; ++i)
        s.frame();
    near(s.painted_opacity(2), 0.5, 1e-4, "populate: half way at 50 ms");
    for (int i = 0; i < 5; ++i)
        s.frame();
    check(!s.vt.running(), "populate: over at 100 ms");
    near(s.painted_opacity(2), 1.0, 0.0, "populate: the item shows its own opacity after");

    // ---- a child hidden: the one after it moves ----------------------------------
    s.kids[1]->visible = false;
    s.frame();
    check(s.vt.running(), "move: the third child is on its way");
    near(s.x(2), 100.0, 1e-4, "move: it starts where it was");
    for (int i = 0; i < 5; ++i)
        s.frame();
    near(s.x(2), 100.0 + (50.0 - 100.0) * in_out_quad(0.5), 1e-3, "move: half way along InOutQuad");
    check(s.row.measured().w == 90.0f, "the row's size is its final one while the child moves");
    for (int i = 0; i < 5; ++i)
        s.frame();
    near(s.x(2), 50.0, 0.0, "move: arrived");
    check(!s.vt.running(), "move: over");

    // ---- shown again: added, and the third moves back ------------------------------
    g_setups.clear();
    s.kids[1]->visible = true;
    s.frame();
    near(s.x(1), 50.0, 1e-4, "add: until its pause ends, x is where it was last laid out");
    near(s.x(2), 50.0, 1e-4, "add displaces the third, which starts where it was");
    bool saw = false;
    for (const Seen& e : g_setups)
        if (e.index == 1)
        {
            saw = true;
            check(e.targets.size() == 1 && e.targets[0] == 1, "ViewTransition.targetIndexes: [1]");
            near(e.dx, 50.0, 0.0, "ViewTransition.destination.x: 50");
        }
    check(saw, "setup ran for the added child, with ViewTransition.index 1");
    // ViewTransition.index * 10 ms of pause: 10 ms, then 100 ms of move.
    s.frame();
    near(s.x(1), 200.0, 1e-4, "add: the pause over, x starts at `from`, 200");
    for (int i = 0; i < 5; ++i)
        s.frame();   // 60 ms: 50 ms into the move
    near(s.x(1), 200.0 + (50.0 - 200.0) * 0.5, 1e-3, "add: after its pause, half way to 50");
    near(s.x(2), 50.0 + 50.0 * in_out_quad(0.6), 1e-3, "the third, 60 ms into its move back to 100");

    // ---- two layout passes in a frame start nothing twice ----------------------------
    s.frame(2);
    near(s.x(1), 200.0 + (50.0 - 200.0) * 0.6, 1e-3, "a second pass in the frame changes nothing");

    // ---- moved while it moves: from where it is shown ---------------------------------
    s.kids[0]->visible = false;   // child 1 now goes to 0
    s.frame();
    const float here = s.x(1);
    near(here, 200.0 + (50.0 - 200.0) * 0.6, 1e-3, "interrupted: the move starts where the add had got to");
    for (int i = 0; i < 5; ++i)
        s.frame();
    near(s.x(1), here + (0.0 - here) * in_out_quad(0.5), 1e-3, "interrupted: half way to 0 from there");
    for (int i = 0; i < 6; ++i)
        s.frame();
    near(s.x(1), 0.0, 0.0, "interrupted: arrived at 0");
    check(!s.vt.running(), "everything has arrived");

    // ---- a child taken out of the row is forgotten; put back, it is added ---------------
    dil::Item* third = s.kids[2];
    s.row.children.erase(s.row.children.begin() + 2);
    s.frame();
    check(!s.vt.running(), "nothing moves when the last child goes");
    s.row.children.push_back(third);
    s.frame();
    check(s.vt.running(), "a child put back is added again");
    near(s.x(2), 0.0, 1e-4, "as a new child, at the corner until its pause ends");
    s.frame();
    s.frame();
    near(s.x(2), 200.0, 1e-4, "then at `from`");
    s.add.enabled = false;
    s.kids[0]->visible = true;
    s.frame();
    near(s.x(0), 0.0, 0.0, "a disabled add: the child appears where it goes");
    for (int i = 0; i < 20; ++i)
        s.frame();
    check(!s.vt.running(), "all over");

    // ---- painting and taps see the moving values, and put the own ones back -----------
    RowScene p;
    p.frame();
    p.vt.swap();
    near(p.kids[0]->opacity, 0.0, 1e-5, "swapped: the item paints at the run's opacity");
    p.vt.swap();
    near(p.kids[0]->opacity, 1.0, 0.0, "swapped back: its own again");
}

// ---- AnchorAnimation ---------------------------------------------------------------

void anchor_animation()
{
    dil::Rectangle parent;
    parent.w_mode = dil::SizeMode::Affine;
    parent.w_off  = 400.0f;
    parent.h_mode = dil::SizeMode::Affine;
    parent.h_off  = 300.0f;

    dil::Rectangle* tag  = box(40.0f, 20.0f);
    dil::Rectangle* rider = box(10.0f, 10.0f);
    dil::Anchors    tag_a, rider_a;
    tag_a.left     = dil::AnchorRef{ &parent, dil::AnchorLine::Left };
    tag->anchors   = &tag_a;
    rider_a.left   = dil::AnchorRef{ tag, dil::AnchorLine::Right };
    rider->anchors = &rider_a;
    rider->y       = 50.0f;
    parent.add(tag);
    parent.add(rider);

    dil::Transition      t;
    dil::AnchorAnimation aa;
    aa.ms = 100.0f;
    dil::Item* const items[] = { tag };
    aa.set_items(items, 1);
    t.add(&aa);

    const dil::Rect where{ 20.0f, 30.0f, 400.0f, 300.0f };
    auto frame = [&](bool tick) {
        dil::Frame f = open_frame();
        if (tick)
            t.tick(kDt, true);
        lay_out(f.ctx, parent, where);
        dil::end(f);
    };
    frame(false);
    near(tag->frame.x - where.x, 0.0, 0.0, "anchored left");

    // The state changes: the transition is started, then the anchors change.
    t.run(false);
    tag_a.left  = dil::AnchorRef{};
    tag_a.right = dil::AnchorRef{ &parent, dil::AnchorLine::Right };
    check(aa.take_layout(), "a started AnchorAnimation asks for a layout");
    frame(false);
    near(tag->frame.x - where.x, 0.0, 1e-4, "the frame of the change: still where it was");
    for (int i = 0; i < 5; ++i)
    {
        frame(true);
        check(aa.take_layout(), "...and one every frame it moves");
    }
    near(tag->frame.x - where.x, 180.0, 1e-3, "half way to the right edge, linear");
    near(rider->frame.x - where.x, 220.0, 1e-3, "what follows it follows it on the way");

    // The parent grows while it moves: it heads for the new edge.
    const dil::Rect wider{ 20.0f, 30.0f, 500.0f, 300.0f };
    parent.w_off = 500.0f;
    {
        dil::Frame f = open_frame();
        t.tick(kDt, true);
        lay_out(f.ctx, parent, wider);
        dil::end(f);
    }
    near(tag->frame.x - where.x, 460.0 * 0.6, 1e-3, "towards where the anchors put it now");
    parent.w_off = 400.0f;
    for (int i = 0; i < 4; ++i)
        frame(true);
    near(tag->frame.x - where.x, 360.0, 0.0, "arrived at the right edge");
    check(tag_a.motion == nullptr, "it lets go of the item at the end");
    check(aa.take_layout(), "one more layout once it ends");
    check(!aa.take_layout(), "and then none");

    // Backwards, along InCubic: 1 - e(1 - t).
    aa.easing = dil::Easing::InCubic;
    t.run(true);
    tag_a.right = dil::AnchorRef{};
    tag_a.left  = dil::AnchorRef{ &parent, dil::AnchorLine::Left };
    frame(false);
    for (int i = 0; i < 5; ++i)
        frame(true);
    near(tag->frame.x - where.x, 360.0 + (0.0 - 360.0) * (1.0 - in_cubic(0.5)), 1e-3,
         "backwards: half way along 1 - InCubic(1 - t)");

    // Stopped half way: it goes where its anchors say.
    t.stop();
    check(tag_a.motion == nullptr, "stopped: it lets go");
    frame(false);
    near(tag->frame.x - where.x, 0.0, 0.0, "stopped: at its anchors at once");

    // Started again half way: from where it is.
    t.run(false);
    tag_a.left  = dil::AnchorRef{};
    tag_a.right = dil::AnchorRef{ &parent, dil::AnchorLine::Right };
    frame(false);
    for (int i = 0; i < 3; ++i)
        frame(true);
    const float mid = tag->frame.x - where.x;
    t.run(true);
    tag_a.right = dil::AnchorRef{};
    tag_a.left  = dil::AnchorRef{ &parent, dil::AnchorLine::Left };
    frame(false);
    near(tag->frame.x - where.x, mid, 1e-3, "sent back half way: it starts where it was");
    for (int i = 0; i < 11; ++i)
        frame(true);
    near(tag->frame.x - where.x, 0.0, 0.0, "and gets back");

    delete tag;
    delete rider;
}

// ---- ParentAnimation ----------------------------------------------------------------

void parent_animation()
{
    dil::Rectangle screen;
    screen.w_mode = dil::SizeMode::Affine;
    screen.w_off  = 600.0f;
    screen.h_mode = dil::SizeMode::Affine;
    screen.h_off  = 600.0f;
    dil::Rectangle* a = box(100.0f, 100.0f);
    dil::Rectangle* b = box(100.0f, 100.0f);
    dil::Rectangle* v = box(10.0f, 10.0f);
    a->x = 0.0f;
    a->y = 0.0f;
    b->x = 200.0f;
    b->y = 200.0f;
    v->x = 100.0f;
    v->y = 0.0f;
    screen.add(a);
    screen.add(b);
    screen.add(v);
    dil::Rectangle* item = box(20.0f, 20.0f);
    item->x = 10.0f;
    item->y = 10.0f;
    a->add(item);

    dil::Transition      t;
    dil::ParentAnimation pa;
    dil::PauseAnimation  wait;
    wait.ms = 100.0f;
    pa.add(&wait);
    pa.via = v;
    dil::Item* const items[] = { item };
    pa.set_items(items, 1);
    t.add(&pa);

    const dil::Rect where{ 0.0f, 0.0f, 600.0f, 600.0f };
    auto frame = [&](bool tick) {
        dil::Frame f = open_frame();
        if (tick)
            t.tick(kDt, true);
        lay_out(f.ctx, screen, where);
        dil::end(f);
    };
    frame(false);
    near(item->frame.x, 10.0, 0.0, "in a, at 10, 10");

    // The state changes: the transition starts, then the ParentChange moves it
    // to b, keeping its place: x and y in b's terms.
    t.run(false);
    check(!pa.route(v, b, -1), "an item the animation does not name goes straight there");
    check(pa.route(item, b, -1), "the item goes through via");
    check(item->parent == v, "held in via");
    check(dil::transit_home(item) == b, "on its way to b");
    item->x = 10.0f - 200.0f;
    item->y = 10.0f - 200.0f;
    frame(false);
    near(item->frame.x, 10.0, 1e-4, "in via, still at 10 on the screen (x)");
    near(item->frame.y, 10.0, 1e-4, "in via, still at 10 on the screen (y)");
    item->x = 20.0f;   // the NumberAnimation would move these; here, a jump
    item->y = 30.0f;
    frame(true);
    near(item->frame.x, 220.0, 1e-4, "in via, placed in b's terms (x)");
    near(item->frame.y, 230.0, 1e-4, "in via, placed in b's terms (y)");
    for (int i = 0; i < 10; ++i)
        frame(true);
    check(item->parent == b, "the animation over: in b");
    check(dil::transit_home(item) == nullptr, "no longer on its way");
    near(item->frame.x, 220.0, 0.0, "in b, where it was shown");

    // Stopped on the way: it goes home at once.
    t.run(false);
    check(pa.route(item, a, 0), "back to a, through via");
    check(item->parent == v, "held in via again");
    frame(true);
    t.stop();
    check(item->parent == a, "stopped: in a");
    check(a->children.size() == 1 && a->children[0] == item, "at the place it was given");

    // Not armed: no transition started.
    check(!pa.route(item, b, -1), "with no transition starting, it takes nothing");

    delete item;
    delete a;
    delete b;
    delete v;
}

} // namespace

int main()
{
    row_transitions();
    printf("ok   a Row's populate, add and move\n");
    anchor_animation();
    printf("ok   AnchorAnimation\n");
    parent_animation();
    printf("ok   ParentAnimation's via\n");
    printf("\n%d of %d checks passed\n", checks - failures, checks);
    return failures ? 1 : 0;
}
