// Drives tests\text-strings\twoway-screen.dil: `<=>` between a screen and
// instances, instance and instance, a TextInput, a built-in property, a
// declared two-way property, and a delegate and its row.
//
//   tests\text-strings\screen-test.ps1 -Name twoway-screen
#include <stdio.h>

#include <string>

#define private public
#define protected public
#include "twoway-screen.dil.h"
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

void same(const std::string& got, const std::string& want, const std::string& what)
{
    check(got == want, what + " (got '" + got + "', want '" + want + "')");
}

double g_now = 0.0;
dil::Frame g_last;

void frames(ui::TwowayScreen& s, int n = 2)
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
    ui::TwowayScreen s;
    frames(s);

    // Start: the side written on takes the other's value.
    same(s.n_first_.value(), 1, "first.value starts as page");
    same(s.n_second_.value(), 1, "second.value starts as first.value");
    same(s.fromOwn(), 3, "a declared <=> starts as the element's own default");
    same(s.n_own_.value(), 3, "...and leaves it as it was");
    same(s.fromMoved(), 9, "a declared <=> takes the element's constant");
    same(s.n_moved_.value(), 9, "...which the element keeps");
    same(s.n_field_.text(), "start", "TextInput.text starts as name");

    // An instance changes its own value: both ways along the chain.
    s.n_first_.set_value(s.n_first_.value() + 1);   // a change the screen cannot see
    frames(s);
    same(s.page(), 2, "first changed itself: page follows");
    same(s.n_second_.value(), 2, "...and second follows first");

    s.n_second_.set_value(s.n_second_.value() + 1);   // a change the screen cannot see
    frames(s);
    same(s.n_first_.value(), 3, "second changed itself: first follows");
    same(s.page(), 3, "...and page follows first");

    // The screen's side changes.
    s.set_page(10);
    frames(s);
    same(s.n_first_.value(), 10, "page set: first follows");
    same(s.n_second_.value(), 10, "...and second");

    // Declared two-way, both directions.
    s.n_own_.set_value(s.n_own_.value() + 1);   // a change the screen cannot see
    frames(s);
    same(s.fromOwn(), 4, "own changed itself: fromOwn follows");
    s.set_fromOwn(20);
    frames(s);
    same(s.n_own_.value(), 20, "fromOwn set: own follows");

    // A TextInput: typing is a change dilc cannot see.
    s.n_field_.set_text("typed");
    frames(s);
    same(s.name(), "typed", "typing in the field: name follows");
    s.set_name("x");
    frames(s);
    same(s.n_field_.text(), "x", "name set: the field follows");

    // A handler writing the bound side writes the other side instead, so the
    // link survives.
    {
        g_now += 0.016;
        dil::set_frame_time(0.016f, g_now);
        dil::Frame f = dil::begin_region(dil::Rect{ 0.0f, 0.0f, 300.0f, 400.0f }, 1.0f);
        s.build(f.ctx);
        s.fn_writeBound(f.ctx);
        dil::end(f);
    }
    frames(s);
    same(s.page(), 40, "first.value = 40 in a handler wrote page");
    same(s.n_first_.value(), 40, "...and first shows it");
    check(s.tint() == dil::Color(0xFF0000FFu), "swatch.color written: tint follows");
    s.set_page(41);
    frames(s);
    same(s.n_first_.value(), 41, "the link still holds after the handler's write");
    s.set_tint(dil::Color(0xFF00FF00u));
    frames(s);
    check(s.n_swatch_.color == dil::Color(0xFF00FF00u), "tint set: the swatch follows");

    // A delegate and its row: a tap on the first row's Stepper counts up in
    // the delegate, and the row in the list follows. Six rows of 20 come
    // before the block.
    same(s.todos()[0].count, 0, "row 0 starts at 0");
    dil::input::press(1, 10.0f, 130.0f, g_now);
    frames(s, 2);
    dil::input::release(1, 10.0f, 130.0f, g_now);
    frames(s, 3);
    same(s.todos()[0].count, 1, "the delegate counted up: its row follows");
    same(s.todos()[1].count, 5, "the other row is left alone");

    // A list, watched by its revision: the Picker appends in place.
    same((long long)s.n_pk_.picked().size(), 1, "picked starts as tags");
    {
        g_now += 0.016;
        dil::set_frame_time(0.016f, g_now);
        dil::Frame f = dil::begin_region(dil::Rect{ 0.0f, 0.0f, 300.0f, 400.0f }, 1.0f);
        s.build(f.ctx);
        s.n_pk_.fn_add(f.ctx, "y");
        dil::end(f);
    }
    frames(s);
    same((long long)s.tags().size(), 2, "the Picker appended: tags follows");
    same(s.tags().size() > 1 ? s.tags()[1] : std::string(), "y", "...with what it appended");
    s.set_tags({ "p", "q", "r" });
    frames(s);
    same((long long)s.n_pk_.picked().size(), 3, "tags set: picked follows");

    printf("%d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
