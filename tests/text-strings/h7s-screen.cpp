// Drives tests\text-strings\h7s-screen.dil (screens): the
// test reports two screens and plays the host that says which one the app's
// window is on and moves it when asked.
//
//   tests\text-strings\screen-test.ps1 -Name h7s-screen
#include <stdio.h>

#include <memory>
#include <string>

#include "h7s-screen.dil.h"
#include "dil/runtime/dil_screen.h"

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

void frame(ui::H7sScreen& s)
{
    g_now += kDt;
    dil::set_frame_time(kDt, g_now);
    dil::Frame f = dil::begin_region(dil::Rect{ 0.0f, 0.0f, 400.0f, 300.0f }, 1.0f);
    s.build(f.ctx);
    dil::end(f);
}

// The host: the app's own window is on screen g_on; a move puts it there.
int g_on    = 0;
int g_moves = 0;
int on_screen(const dil::WindowState*) { return g_on; }
void move_to(const dil::WindowState* w, int screen)
{
    check(w == nullptr, "the app's own window is the one moved");
    ++g_moves;
    g_on = screen;
    dil::screen::window_screen_changed();
}

} // namespace

int main()
{
    // No host: one screen, made from the display metrics.
    {
        auto s = std::make_unique<ui::H7sScreen>();
        frame(*s);
        same(s->tCount(), 1, "with no screens reported there is one");
        same(s->tName(), "", "...without a name");
        same(s->tState(), "active", "Dil.application.state is Application.state");
    }

    std::vector<dil::screen::Info> list(2);
    list[0].name = "DISPLAY1"; list[0].manufacturer = "DEL"; list[0].model = "U2719D"; list[0].serial_number = "ABC123";
    list[0].width = 1920; list[0].height = 1080;
    list[0].avail_width = 1920; list[0].avail_height = 1040;
    list[1].name = "DISPLAY2"; list[1].x = 1920; list[1].width = 1280; list[1].height = 1024;
    list[1].avail_x = 1920; list[1].avail_width = 1280; list[1].avail_height = 984;
    list[1].device_pixel_ratio = 1.25f;
    dil::screen::set_screens(list);
    dil::screen::set_window_screen_hooks(&on_screen, &move_to);

    auto s = std::make_unique<ui::H7sScreen>();
    frame(*s);
    frame(*s);
    same(s->tCount(), 2, "Application.screens lists both");
    same(s->tSecond(), "DISPLAY2", "Dil.application.screens[1].name");
    check(s->tRatio() > 1.24 && s->tRatio() < 1.26, "...and its devicePixelRatio");
    same(s->tName(), "DISPLAY1", "Screen.name: the screen the window is on");
    same(s->tMaker(), "DEL/U2719D/ABC123", "Screen.manufacturer, model, serialNumber");
    same((long long)s->tAvail(), 3200, "Screen.desktopAvailableWidth: every screen's work area together");
    same(s->tWindowScreen(), "DISPLAY1", "the window's screen, from the start");
    same(s->tLabel(), "DISPLAY1", "an element's own binding reads its window's screen");

    // The user drags the window to the second screen.
    g_on = 1;
    dil::screen::window_screen_changed();
    frame(*s);
    frame(*s);
    same(s->tName(), "DISPLAY2", "moved by the user: Screen.name follows");
    same((long long)s->tVirtualX(), 1920, "...and Screen.virtualX");
    same(s->tWindowScreen(), "DISPLAY2", "...and the window's screen");
    same(g_moves, 0, "following it moves nothing");

    // Back on the first, then assigned the second: the host is asked.
    g_on = 0;
    dil::screen::window_screen_changed();
    frame(*s);
    frame(*s);
    same(s->tWindowScreen(), "DISPLAY1", "back on the first");
    {
        dil::Frame f = dil::begin_region(dil::Rect{ 0.0f, 0.0f, 400.0f, 300.0f }, 1.0f);
        s->build(f.ctx);
        s->fn_toSecond(f.ctx);
        dil::end(f);
    }
    frame(*s);
    frame(*s);
    same(g_moves, 1, "assigning `screen` asks the host to move the window");
    same(s->tName(), "DISPLAY2", "...and it is there");

    printf("%d/%d checks passed\n", checks - failures, checks);
    return failures ? 1 : 0;
}
