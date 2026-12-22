#!/usr/bin/env python3
"""v8 stage 5, the animation runtime tests: they link the animation files
without dil.cpp, where the frame-scheduling functions live, so each test
defines them. The stage 1 test records what is asked for and checks it.
Applied once; see patch.py.
"""
from patch import edit

T = "tests/runtime-anim-states/anim-elements-test.cpp"
edit(T, """} // namespace

int main()
{
    curves();""", """// ---- frame scheduling (v8 stage 5) ------------------------------------------------

// What the animations asked for since the last take, and the clock
// want_frame_in() counts from.
dil::FrameWants g_wants;
double          g_clock = 0.0;

void frame_wants()
{
    Target t;
    const dil::AnimProp props[] = { { write1, read1 } };

    // A started animation asks for the frame it begins in, and every frame it
    // runs in asks for the next; the one it ends in does not.
    dil::NumberAnimation a;
    a.ms     = 100.0f;
    a.to     = 1.0f;
    a.has_to = true;
    a.set_props(props, 1, &t);
    g_wants = dil::FrameWants{};
    check(g_wants.idle(), "nothing asked before anything starts");
    a.start();
    check(g_wants.next, "start() asks for the next frame");
    g_wants = dil::FrameWants{};
    a.tick(0.05f, true);
    check(g_wants.next, "running, it asks for the next frame");
    g_wants = dil::FrameWants{};
    a.tick(0.06f, true);
    check(!a.running() && g_wants.idle(), "the frame it ends in asks for nothing");

    // Paused, it asks for nothing; resumed, it asks again.
    a.start();
    a.tick(0.01f, true);
    a.pause();
    g_wants = dil::FrameWants{};
    a.tick(0.01f, true);
    check(g_wants.idle(), "paused, it asks for nothing");
    a.resume();
    check(g_wants.next, "resume() asks for the next frame");
    a.stop();

    // Not settled yet, it waits without asking again: start() already asked.
    g_wants = dil::FrameWants{};
    a.start();
    g_wants = dil::FrameWants{};
    a.tick(0.01f, false);
    check(g_wants.idle(), "waiting for the component to settle asks for nothing more");
    a.stop();

    // A follower asks while it moves, and during a delay asks for its end.
    dil::AnimReal f;
    f.set(0.0f);
    g_wants = dil::FrameWants{};
    f.to(1.0f, dil::AnimSpec{ 100.0f });
    check(g_wants.next, "a follower told to move asks for the next frame");
    g_wants = dil::FrameWants{};
    f.step(0.05f);
    check(g_wants.next, "a follower on its way asks for the next frame");
    g_wants = dil::FrameWants{};
    f.step(0.06f);
    check(g_wants.idle(), "a follower that arrived asks for nothing");

    dil::AnimSpec later{ 100.0f };
    later.delay = 300.0f;
    f.to(0.0f, later);
    g_wants = dil::FrameWants{};
    g_clock = 10.0;
    f.step(0.1f);
    near(g_wants.at, 10.2, 1e-6, "waiting out a delay, a follower asks for the moment it ends");
    check(!g_wants.next, "...and not for the next frame");
}

} // namespace

namespace dil {

void want_next_frame() { g_wants.next = true; }
void want_frame_at(double time)
{
    if (time < g_wants.at)
        g_wants.at = time;
}
void want_frame_in(double seconds) { want_frame_at(g_clock + seconds); }
FrameWants take_frame_wants()
{
    const FrameWants w = g_wants;
    g_wants = FrameWants{};
    return w;
}

} // namespace dil

int main()
{
    curves();""")

edit(T, """    transitions();
    printf("ok   transitions holding followers, reversed, released, jumped\\n");
""", """    transitions();
    printf("ok   transitions holding followers, reversed, released, jumped\\n");
    frame_wants();
    printf("ok   what running, paused, arriving and delayed animations ask for\\n");
""")

A = "tests/runtime-anim/anim-test.cpp"
s = open(A, encoding="utf-8").read()
i = s.index("int main()")
edit(A, s[i:i + len("int main()")], """// v8 stage 5: the animation runtime asks dil.cpp for frames, which this test
// does not link; nothing here looks at what is asked.
namespace dil {
void want_next_frame() {}
void want_frame_at(double) {}
void want_frame_in(double) {}
} // namespace dil

int main()""")
