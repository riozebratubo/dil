// dil::windows and the Windows global (2026-10-27): every Window in one
// place, windows created while running, whose each one is, what a modal one
// blocks, what may be asked of one, and where one was left.
//
// A desktop host is stood in for by a WindowHost that opens nothing: with
// one installed, a Window is a window of its own (as on Windows, Linux and
// the Mac) and its frames are not the screen's.

#include "windows_probe.dil.h"

#include "dil/runtime/dil_input.h"
#include "dil/runtime/dil_settings.h"
#include "dil/runtime/dil_toast.h"
#include "dil/runtime/dil_window.h"
#include "dil/runtime/dil_windows.h"
#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <stdio.h>

#include <algorithm>
#include <string>
#include <vector>

using dil::test::Screen;
using Probe = ui::WindowsProbe;

namespace {

std::vector<std::string>          g_opened, g_closed, g_forgotten;
std::vector<dil::input::Session*> g_sessions;

dil::input::Session* host_open(dil::WindowState& w)
{
    g_opened.push_back(w.title);
    g_sessions.push_back(dil::input::new_session());
    return g_sessions.back();
}

void host_close(dil::WindowState& w)
{
    g_closed.push_back(w.title);
}

// What the host is told when a Window's state is about to be destroyed (WindowHost::forget): the
// desktop hosts drop their record of it there -- they kept it, pointing at the freed state, before.
void host_forget(dil::WindowState& w)
{
    g_forgotten.push_back(w.title);
}

const dil::WindowHost kHost = { &host_open, &host_close, &host_forget };

struct Hosted
{
    Hosted()
    {
        g_opened.clear();
        g_closed.clear();
        g_forgotten.clear();
        dil::set_window_host(&kHost);
    }
    ~Hosted() { dil::set_window_host(nullptr); }
};

dil::test::ScreenOptions options()
{
    dil::test::ScreenOptions o;
    o.width  = 400;
    o.height = 300;
    return o;
}

dil::WindowState* state(const char* title)
{
    return dil::windows::state_of(dil::windows::find(title));
}

} // namespace

DIL_TEST(Windows, registry_follows_shown_and_hidden)
{
    Hosted h;
    Screen<Probe> s(options());
    VERIFY(s.settle());
    COMPARE(s->listed(), 9);   // tool, inner, free, given, kept, appModal, appModal2, helper, stuck
    COMPARE(s->open(), 0);
    COMPARE(s->up(), 0);

    const int before = s->changes();
    s.call(&Probe::fn_showTool);
    VERIFY(s.settle());
    COMPARE(s->open(), 1);
    COMPARE(s->up(), 1);
    VERIFY(s->changes() > before);
    COMPARE(g_opened.size(), (size_t)1);
    COMPARE(g_opened[0], std::string("Tool"));

    // Asked through Windows: hidden in the next frame, by the Window itself.
    s.call(&Probe::fn_hideAll);
    VERIFY(s.settle());
    COMPARE(s->open(), 0);
    VERIFY(!state("Tool")->visible);

    s.call(&Probe::fn_showToolThroughWindows);
    VERIFY(s.settle());
    COMPARE(s->open(), 1);
}

DIL_TEST(Windows, created_while_running)
{
    Hosted h;
    Screen<Probe> s(options());
    VERIFY(s.settle());
    const int listed = s->listed();
    const int inits  = ui::Tally::inits();

    s.call(&Probe::fn_openDoc);
    VERIFY(s.settle());
    s.call(&Probe::fn_openDoc);
    VERIFY(s.settle());
    COMPARE(ui::Tally::inits(), inits + 2);   // the derived component's own onCompleted ran
    COMPARE(s->listed(), listed + 2);
    COMPARE(s->open(), 2);
    // Shown in the handler that created it: opened once its bindings ran, with its own title and size.
    VERIFY(std::find(g_opened.begin(), g_opened.end(), std::string("doc 2")) != g_opened.end());
    COMPARE(state("doc 2")->width, 300);
    COMPARE(state("doc 2")->height, 200);
    COMPARE(s->heldTitle(), std::string("doc 2"));   // a handle given to a `property Window`
    VERIFY(state("doc 1") && state("doc 1")->visible);
    // In the overlay, as a written Window is: not one of the container's children, so not laid out or
    // painted in the main window.
    const std::vector<dil::Item*>* kids = s.find("#box").item()->child_list();
    VERIFY(!kids || kids->empty());

    // Closed through Windows: onClosing is asked, and it may say no.
    s.call(&Probe::fn_vetoLast);
    const int closings = ui::Tally::closings();
    s.call(&Probe::fn_closeLastThroughWindows);
    VERIFY(s.settle());
    COMPARE(ui::Tally::closings(), closings + 1);
    COMPARE(s->open(), 2);

    // closeAll() asks each: doc 1 goes and, destroyOnClose, is destroyed.
    s.call(&Probe::fn_closeAll);
    VERIFY(s.settle());
    COMPARE(s->open(), 1);   // doc 2 said no again
    COMPARE(s->listed(), listed + 1);
    VERIFY(!dil::windows::find("doc 1"));
    VERIFY(dil::windows::find("doc 2"));
    // The host hears of the destroyed one -- after it was closed -- and of no other.
    COMPARE(g_forgotten.size(), (size_t)1);
    COMPARE(g_forgotten[0], std::string("doc 1"));
    VERIFY(std::find(g_closed.begin(), g_closed.end(), std::string("doc 1")) != g_closed.end());
}

// Three onClosing, one based on another and the last native: the first to refuse is the
// answer.
DIL_TEST(Windows, every_closing_is_asked)
{
    Hosted h;
    Screen<Probe> s(options());
    VERIFY(s.settle());
    s.call(&Probe::fn_openStrict);
    VERIFY(s.settle());
    const int open = s->open(), base = ui::Tally::closings(), own = ui::Tally::stricter();
    auto ask = [&](bool veto, bool keep, bool hold) {
        s.call_with([&](Probe& p, const dil::Ctx& c) { p.fn_strictAnswers(c, veto, keep, hold); });
        s.call(&Probe::fn_closeStrict);
        VERIFY(s.settle());
    };
    ask(true, false, false);   // the base's refuses: the other is not asked
    COMPARE(ui::Tally::closings(), base + 1);
    COMPARE(ui::Tally::stricter(), own);
    COMPARE(s->open(), open);
    ask(false, true, false);
    COMPARE(ui::Tally::closings(), base + 2);
    COMPARE(ui::Tally::stricter(), own + 1);
    COMPARE(s->open(), open);
    ask(false, false, true);
    COMPARE(ui::Tally::stricter(), own + 2);
    COMPARE(s->open(), open);
    ask(false, false, false);
    COMPARE(ui::Tally::closings(), base + 4);
    COMPARE(ui::Tally::stricter(), own + 3);
    COMPARE(s->open(), open - 1);

    s.call(&Probe::fn_showStuck);
    VERIFY(s.settle());
    COMPARE(s->open(), open);
    s.call(&Probe::fn_closeStuck);
    VERIFY(s.settle());
    COMPARE(s->open(), open);
}

DIL_TEST(Windows, from_delegates)
{
    Hosted h;
    Screen<Probe> s(options());
    VERIFY(s.settle());
    const int listed = s->listed();
    s.call(&Probe::fn_addNames);
    VERIFY(s.settle());
    COMPARE(s->listed(), listed + 4);
    VERIFY(dil::windows::find("rep a") && dil::windows::find("inst b"));
    // A Repeater's Window is not placed among the items next to the Repeater.
    if (const std::vector<dil::Item*>* kids = s.find("#repBox").item()->child_list())
        for (dil::Item* k : *kids)
            VERIFY(!dil::windows::state_of(k));
}

DIL_TEST(Windows, ownership)
{
    Hosted h;
    Screen<Probe> s(options());
    VERIFY(s.settle());
    s.call(&Probe::fn_showTool);
    s.call(&Probe::fn_showInner);
    s.call(&Probe::fn_showFree);
    s.call(&Probe::fn_showGiven);
    VERIFY(s.settle());
    s.call(&Probe::fn_readOwners);
    VERIFY(s->innerOwnedByTool());   // written inside it
    VERIFY(s->givenOwnedByTool());   // transientParent: tool
    VERIFY(s->freeIndependent());
    VERIFY(s->toolOwnedByApp());

    // What belongs to a window goes down with it; the independent one stays.
    s.call(&Probe::fn_hideTool);
    VERIFY(s.settle());
    VERIFY(!state("Inner")->visible);
    VERIFY(!state("Given")->visible);
    VERIFY(state("Free")->visible);
    COMPARE(s->open(), 1);
}

DIL_TEST(Windows, modality)
{
    Hosted h;
    Screen<Probe> s(options());
    VERIFY(s.settle());
    s.call(&Probe::fn_showTool);
    s.call(&Probe::fn_showFree);
    s.call(&Probe::fn_showKept);
    VERIFY(s.settle());
    s.call(&Probe::fn_readBlocked);
    VERIFY(!s->toolBlocked() && !s->appBlocked());

    // WindowModal: its whole hierarchy -- what it belongs to and their others (kept belongs to the
    // app's window too) -- but not an independent window's.
    s.call(&Probe::fn_showInner);
    VERIFY(s.settle());
    s.call(&Probe::fn_readBlocked);
    VERIFY(s->toolBlocked());
    VERIFY(s->appBlocked());
    VERIFY(s->keptBlocked());
    VERIFY(!s->freeBlocked());
    VERIFY(!s->innerBlocked());

    // ApplicationModal, belonging to tool: everything but itself and what belongs to it.
    s.call(&Probe::fn_showAppModal);
    VERIFY(s.settle());
    s.call(&Probe::fn_readBlocked);
    VERIFY(s->freeBlocked());
    VERIFY(s->keptBlocked());
    VERIFY(s->toolBlocked());
    VERIFY(s->innerBlocked());
    VERIFY(!s->appModalBlocked());

    // A second ApplicationModal one, shown later: the newest answers first, so it is not blocked by the
    // first, and the first is blocked by it.
    s.call(&Probe::fn_showAppModal2);
    VERIFY(s.settle());
    s.call(&Probe::fn_readBlocked);
    VERIFY(!s->appModal2Blocked());
    VERIFY(s->appModalBlocked());
    // What belongs to the newest is not blocked by an older one either.
    s.call(&Probe::fn_showHelper);
    VERIFY(s.settle());
    s.call(&Probe::fn_readBlocked);
    VERIFY(!s->helperBlocked());

    s.call(&Probe::fn_hideAppModal);
    VERIFY(s.settle());
    s.call(&Probe::fn_readBlocked);
    VERIFY(!s->appModal2Blocked());
    VERIFY(s->freeBlocked());   // appModal2 still blocks it
}

// A `property Window` kept past its Window (destroyOnClose) names nothing: it is never walked as the freed
// item it was. Created components come from a pool per type, so a later window of the same type may be
// built at the same place, and the value then names that live window -- never freed memory.
DIL_TEST(Windows, stale_value_names_nothing)
{
    Hosted h;
    Screen<Probe> s(options());
    VERIFY(s.settle());
    s.call(&Probe::fn_openDoc);
    VERIFY(s.settle());
    COMPARE(s->heldTitle(), std::string("doc 1"));
    s.call(&Probe::fn_closeAll);
    VERIFY(s.settle());
    VERIFY(!dil::windows::find("doc 1"));
    COMPARE(s->heldTitle(), std::string(""));
    s.call(&Probe::fn_makeOthers);
    VERIFY(s.settle());
    s.frames(3);
    const std::string now = s->heldTitle();
    VERIFY(now.empty() || dil::windows::find(now));
}

DIL_TEST(Windows, last_request_wins)
{
    Hosted h;
    Screen<Probe> s(options());
    VERIFY(s.settle());
    s.call(&Probe::fn_showTool);
    VERIFY(s.settle());
    s.call(&Probe::fn_hideThenShowTool);
    VERIFY(s.settle());
    VERIFY(state("Tool")->visible);
}

DIL_TEST(Windows, focus)
{
    Hosted h;
    Screen<Probe> s(options());
    VERIFY(s.settle());
    s.call(&Probe::fn_showTool);
    VERIFY(s.settle());
    COMPARE(s->frontTitle(), std::string(""));   // the app's own window
    VERIFY(s->appHasKeys());

    dil::windows::activated(state("Tool"));
    VERIFY(s.settle());
    COMPARE(s->frontTitle(), std::string("Tool"));
    VERIFY(s->front() == dil::windows::find("Tool"));

    dil::windows::activated(nullptr);   // another app has the keyboard
    VERIFY(s.settle());
    VERIFY(!s->appHasKeys());
    COMPARE(s->frontTitle(), std::string(""));

    dil::windows::activated(&dil::main_window());
    VERIFY(s.settle());
    VERIFY(s->appHasKeys());
    COMPARE(s->frontTitle(), std::string(""));
}

DIL_TEST(Windows, cascade)
{
    Hosted h;
    Screen<Probe> s(options());
    VERIFY(s.settle());
    s.call(&Probe::fn_showTool);
    s.call(&Probe::fn_showFree);
    VERIFY(s.settle());
    dil::window_moved(*state("Tool"), 100, 80, 200, 100, 2);
    s.call(&Probe::fn_cascade);
    VERIFY(s.settle());
    COMPARE(state("Tool")->x, 100);
    COMPARE(state("Free")->x, 130);
    COMPARE(state("Free")->y, 110);
}

DIL_TEST(Windows, remembered_between_runs)
{
    Hosted h;
    const std::string store = "windows-remember.settings";   // in the directory the test runs in
    remove(store.c_str());
    dil::settings::open(store);
    {
        Screen<Probe> s(options());
        VERIFY(s.settle());
        s.call(&Probe::fn_showKept);
        VERIFY(s.settle());
        // Where the user left it, as the host reports it; then maximised.
        dil::window_moved(*state("Kept"), 140, 90, 500, 350, 2);
        dil::window_moved(*state("Kept"), 0, 0, 1920, 1000, 4);
        s.call(&Probe::fn_hideKept);
        VERIFY(s.settle());
    }
    dil::settings::open(store);   // as the next run finds it
    {
        Screen<Probe> s(options());
        VERIFY(s.settle());
        s.call(&Probe::fn_showKept);
        VERIFY(s.settle());
        const dil::WindowState* k = state("Kept");
        VERIFY(k);
        COMPARE(k->x, 140);
        COMPARE(k->y, 90);
        COMPARE(k->width, 500);
        COMPARE(k->height, 350);
        COMPARE(k->visibility, 4);   // show() of one left maximised
        VERIFY(k->placed);
    }
    remove(store.c_str());
}

// A Toast.show() toast is drawn over the app's own screen, not also in the
// frame a desktop host ends for each window of its own (Frame::app_screen
// false): it was laid out and drawn in a popup menu's window and every
// Window's, which kept redrawing while it showed (review 2026-11-03e).
DIL_TEST(Windows, toast_only_on_the_app_screen)
{
    Screen<Probe> s(options());
    VERIFY(s.settle());
    dil::toast::show("Saved");
    s.frames(20);   // on screen, past its fade-in

    dil::input::Session* own = dil::input::new_session();
    const dil::Rect      r{ 0.0f, 0.0f, 200.0f, 120.0f };
    auto drawn_in = [&](bool app_screen) {
        dil::Frame f = dil::begin_region(r, 1.0f, own);
        f.app_screen = app_screen;
        dil::end(f);
        return f.ctx.dl->vertex_count();
    };
    const size_t window = drawn_in(false);
    const size_t screen = drawn_in(true);
    dil::input::delete_session(own);
    dil::toast::cancel_all();
    EXPECT2(screen > 0, "the toast draws on the app's screen");
    COMPARE(window, (size_t)0);
}
