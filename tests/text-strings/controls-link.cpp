// Drives tests\text-strings\controls-link.dil: `<=>` with real controls.
//
//   tests\text-strings\screen-test.ps1 -Name controls-link
#include <stdio.h>

#include <string>

#define private public
#define protected public
#include "controls-link.dil.h"
#undef private
#undef protected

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

double g_now = 0.0;

void frames(ui::ControlsLink& s, int n = 3)
{
    for (int i = 0; i < n; ++i)
    {
        g_now += 0.016;
        dil::set_frame_time(0.016f, g_now);
        dil::Frame f = dil::begin_region(dil::Rect{ 0.0f, 0.0f, 300.0f, 400.0f }, 1.0f);
        s.build(f.ctx);
        dil::end(f);
    }
}

} // namespace

int main()
{
    ui::ControlsLink s;
    frames(s);
    same(s.n_tabs_.currentIndex(), 0, "tabs start on page 0");
    same(s.n_pages_.currentIndex(), 0, "pages start on page 0");
    check(s.n_field_.text() == "hello", "the field starts as title");
    check(s.level() > 0.39f && s.level() < 0.41f, "level starts as the slider is (" +
                                                   std::to_string(s.level()) + ")");

    // The screen moves to page 2: both controls follow.
    s.set_page(2);
    frames(s);
    same(s.n_tabs_.currentIndex(), 2, "page set: the TabBar follows");
    same(s.n_pages_.currentIndex(), 2, "...and the SwipeView follows the TabBar");

    // The SwipeView changes by itself, as a swipe would: the TabBar and the
    // screen follow.
    s.n_pages_.set_currentIndex(1);
    frames(s);
    same(s.n_tabs_.currentIndex(), 1, "swiped to 1: the TabBar follows");
    same(s.page(), 1, "...and so does page");

    // The TabBar changes by itself, as a tap would.
    s.n_tabs_.set_currentIndex(0);
    frames(s);
    same(s.n_pages_.currentIndex(), 0, "tapped tab 0: the SwipeView follows");
    same(s.page(), 0, "...and so does page");

    // The field, both ways.
    s.n_field_.set_text("typed");
    frames(s);
    check(s.title() == "typed", "typing: title follows (" + s.title() + ")");
    s.set_title("set");
    frames(s);
    check(s.n_field_.text() == "set", "title set: the field follows (" + s.n_field_.text() + ")");

    // The slider, both ways.
    s.n_slider_.set_value(0.75f);
    frames(s);
    check(s.level() > 0.74f && s.level() < 0.76f, "slider moved: level follows");
    s.set_level(0.2f);
    frames(s);
    check(s.n_slider_.value() > 0.19f && s.n_slider_.value() < 0.21f, "level set: the slider follows");

    printf("%d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
