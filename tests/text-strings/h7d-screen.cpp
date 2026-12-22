// Drives tests\text-strings\h7d-screen.dil (drag out): a host
// of the test's own takes the Automatic drag, and the test plays the platform
// -- the drag passing back over the app's own window, letting go there or
// elsewhere -- through dil::external_drag_*, as a drop target would.
//
//   tests\text-strings\screen-test.ps1 -Name h7d-screen
#include <stdio.h>

#include <memory>
#include <string>

#include "h7d-screen.dil.h"
#include "dil/runtime/dil_window.h"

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

void same(long long got, long long want, const std::string& what)
{
    check(got == want, what + " (got " + std::to_string(got) + ", want " + std::to_string(want) + ")");
}

void same(const std::string& got, const std::string& want, const std::string& what)
{
    check(got == want, what + " (got '" + got + "', want '" + want + "')");
}

const float kDt   = 0.016f;
double      g_now = 0.0;

void frame(ui::H7dScreen& s)
{
    g_now += kDt;
    dil::set_frame_time(kDt, g_now);
    dil::run_frame_tasks();
    dil::Frame f = dil::begin_region(dil::Rect{ 0.0f, 0.0f, 200.0f, 100.0f }, 1.0f);
    s.build(f.ctx);
    dil::end(f);
}

// The host: what it was handed, and whether it takes it.
int          g_handed = 0;
bool         g_takes  = true;
dil::DragOut g_out;

bool host(const dil::DragOut& out)
{
    ++g_handed;
    g_out = out;
    return g_takes;
}

std::string data_of(const char* mime)
{
    for (const auto& kv : g_out.data)
        if (kv.first == mime)
            return kv.second;
    return "<none>";
}

// Press the chip and drag it far enough for the DragHandler to take it.
// Press the chip where it is now -- a DragHandler without a target leaves its
// translation where the last drag took it -- and drag it far enough for the
// DragHandler to take it.
float g_x = 0.0f, g_y = 0.0f;   // where that drag is now

void start_drag(ui::H7dScreen& s, int id)
{
    g_x = (float)s.tChipX() + 16.0f;
    g_y = (float)s.tChipY() + 16.0f;
    dil::input::press(id, g_x, g_y, g_now);
    frame(s);
    for (int i = 1; i <= 4; ++i)
    {
        g_x += 10.0f;
        dil::input::move(id, g_x, g_y, g_now);
        frame(s);
    }
}

} // namespace

int main()
{
    dil::set_drag_out_host(&host);
    auto s = std::make_unique<ui::H7dScreen>();
    frame(*s);
    frame(*s);
    same(s->tKinds(), 12, "Drag.None, Drag.Automatic, Drag.Internal are 0, 1, 2");

    // --- Handed to the host, carrying what it says ---
    start_drag(*s, 1);
    frame(*s);
    same(g_handed, 1, "the Automatic drag is handed to the host once");
    check(s->tLive(), "the chip is dragged while the platform has it");
    same(data_of("text/plain"), "hello 0", "Drag.mimeData's text, from a map literal with a binding in it");
    same(data_of("application/x-fruit"), "fig", "...and its own MIME type");
    same((long long)g_out.urls.size(), 1, "Drag.urls");
    check(!g_out.urls.empty() && g_out.urls[0] == "file:///tmp/a%20b.txt", "...as written");
    check(g_out.window == nullptr, "it started in the app's own window");

    // The platform takes the pointer: the press ends as a cancel, and the
    // handler's Drag.drop() does nothing -- it is the platform's to drop.
    dil::input::cancel(g_now);
    frame(*s);
    frame(*s);
    check(s->tLive(), "a cancel of the press leaves the drag the platform's");
    same(s->tDropped(), 0, "Drag.drop() lands nothing while the platform has it");

    // --- Back over our own window: keys are the MIME types it carries ---
    dil::external_drag_enter(dil::Vec2(120.0f, 50.0f));
    frame(*s);
    check(s->tOverKeyed(), "over a DropArea keyed by one of its MIME types");
    check(dil::external_drag_over(dil::Vec2(120.0f, 50.0f)), "...which the drop target hears it would take");
    dil::external_drag_move(dil::Vec2(170.0f, 50.0f));
    frame(*s);
    check(!s->tOverKeyed(), "moved off it");
    check(!s->tOverOther(), "not over one keyed by Drag.keys alone (expected: a drag that is not internal)");
    check(!dil::external_drag_over(dil::Vec2(170.0f, 50.0f)), "...which would not take it");
    dil::external_drag_move(dil::Vec2(120.0f, 50.0f));
    frame(*s);
    check(dil::external_drag_drop(dil::Vec2(120.0f, 50.0f), {}, "ignored"), "let go over the keyed one");
    frame(*s);
    same(s->tDropped(), 1, "it landed there");
    same(s->tGot(), "hello 0", "...with its text, as another app would see it");
    same(s->tPaths(), "/tmp/a b.txt", "...and its file URL as a path");
    check(g_out.ended != nullptr, "the host was told how to say it ended");
    if (g_out.ended)
        g_out.ended(true);
    frame(*s);
    check(!s->tLive(), "ended: the chip is not dragged");

    // --- Out and let go elsewhere ---
    start_drag(*s, 2);
    frame(*s);
    check(s->tHandler(), "the handler took the second drag");
    same(g_handed, 2, "a second drag is handed over again");
    same(data_of("text/plain"), "hello 1", "...carrying the text as it is now");
    dil::input::cancel(g_now);
    frame(*s);
    if (g_out.ended)
        g_out.ended(false);
    frame(*s);
    check(!s->tLive(), "let go over another app: ended");
    same(s->tDropped(), 1, "nothing of ours took it");

    // --- A host that cannot take it: the drag stays in the app ---
    g_takes = false;
    start_drag(*s, 3);
    frame(*s);
    same(g_handed, 3, "offered to the host");
    check(s->tLive(), "refused, it goes on in the app");
    // The chip's hot spot is its corner: bring that over `plain` (50..100, 50..100).
    {
        const float tx = 60.0f + (g_x - (float)s->tChipX()), ty = 60.0f + (g_y - (float)s->tChipY());
        for (int i = 1; i <= 4; ++i)
        {
            dil::input::move(3, g_x + (tx - g_x) * (float)i / 4.0f, g_y + (ty - g_y) * (float)i / 4.0f, g_now);
            frame(*s);
        }
        dil::input::release(3, tx, ty, g_now);
    }
    frame(*s);
    frame(*s);
    same(s->tDropped(), 11, "...and Drag.drop() lands it in the app (a DropArea with no keys)");

    // --- Drag.Internal: never handed over ---
    g_takes = true;
    {
        dil::Frame f = dil::begin_region(dil::Rect{ 0.0f, 0.0f, 200.0f, 100.0f }, 1.0f);
        s->build(f.ctx);
        s->fn_internal(f.ctx);
        dil::end(f);
    }
    frame(*s);
    start_drag(*s, 4);
    frame(*s);
    same(g_handed, 3, "an Internal drag is not handed to the host");
    dil::input::release(4, g_x, g_y, g_now);
    frame(*s);
    frame(*s);

    printf("%d/%d checks passed\n", checks - failures, checks);
    return failures ? 1 : 0;
}
