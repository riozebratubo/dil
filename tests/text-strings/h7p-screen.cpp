// Drives tests\text-strings\h7p-screen.dil (persist): a first
// instance writes, a second one -- the app started again -- reads it back.
//
//   tests\text-strings\screen-test.ps1 -Name h7p-screen
#include <stdio.h>

#include <memory>
#include <string>

#include "h7p-screen.dil.h"
#include "dil/runtime/dil_settings.h"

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

void frame(ui::H7pScreen& s)
{
    g_now += kDt;
    dil::set_frame_time(kDt, g_now);
    dil::Frame f = dil::begin_region(dil::Rect{ 0.0f, 0.0f, 200.0f, 100.0f }, 1.0f);
    s.build(f.ctx);
    dil::end(f);
}

void tap(ui::H7pScreen& s, float x, float y)
{
    static int id = 1;
    dil::input::press(id, x, y, g_now);
    frame(s);
    dil::input::release(id, x, y, g_now);
    frame(s);
    frame(s);
    ++id;
}

} // namespace

int main()
{
    {
        auto first = std::make_unique<ui::H7pScreen>();
        frame(*first);
        same(first->tBasket(), 0, "a first run starts from the defaults");
        same(first->tNums(), 2, "...the list's default too");
        g_now += 0.016;
        dil::set_frame_time(0.016f, g_now);
        dil::Frame f = dil::begin_region(dil::Rect{ 0.0f, 0.0f, 200.0f, 100.0f }, 1.0f);
        first->build(f.ctx);
        first->fn_fill(f.ctx);
        dil::end(f);
        frame(*first);
        frame(*first);
        tap(*first, 10, 30);    // the second copy of the first block: taps[1]
        tap(*first, 10, 30);
        tap(*first, 110, 10);   // the row whose id is "a"
        tap(*first, 160, 30);   // the row whose label is "B", keyed by persist(key: r.label)
        frame(*first);
    }

    same(dil::settings::get_int("H7pScreen.taps[1]", -1), 2, "a copy's taps under its index");
    same(dil::settings::get_string("H7pScreen.note[a]", "?"), "x", "a copy's note under its row's id");
    same(dil::settings::get_int("H7pScreen.hits[B]", -1), 1, "persist(key: r.label): under the key it names");
    check(dil::settings::get_string("H7pScreen.mood", "").find("Busy") != std::string::npos,
          "an enum kept by its name (" + dil::settings::get_string("H7pScreen.mood", "") + ")");

    auto again = std::make_unique<ui::H7pScreen>();
    frame(*again);
    frame(*again);
    same(again->tBasket(), 2, "the list of structs came back");
    same(again->tFirst(), "Fig:sweet+dry", "...with its nested list");
    same(again->tBest(), "Plum:7", "the struct came back");
    check(again->tBusy(), "the enum came back");
    same(again->tNums(), 3, "the list of ints came back");

    printf("%d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
