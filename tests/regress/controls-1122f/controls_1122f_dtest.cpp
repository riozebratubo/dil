// Controls review 32 (2026-11-22): the fixes, one suite each.
//
//   .\tests\regress\dtest-run.ps1 -Dir controls-1122f -Dil controls-1122f-probe.dil -Cpp controls_1122f_dtest.cpp [-Style x]
#include "controls-1122f-probe.dil.h"

#include "dil/runtime/dil_toast.h"
#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <chrono>
#include <stdio.h>

using dil::test::Screen;
using P = ui::Controls1122fProbe;
using S = Screen<P>;

namespace {

dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 1200.0f;
    o.height = 900.0f;
    o.scale  = 1.0f;   // px == dp
    return o;
}

int high_at(S& s, float x, float y)
{
    int n = -2;
    s.call_with([&](P& p, const dil::Ctx& c) { n = p.fn_highNoteAt(c, x, y); });
    return n;
}

int odd_at(S& s, float x, float y)
{
    int n = -2;
    s.call_with([&](P& p, const dil::Ctx& c) { n = p.fn_oddNoteAt(c, x, y); });
    return n;
}

double ms_since(std::chrono::steady_clock::time_point t0)
{
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
}

} // namespace

// ---- 1. PianoKeyboard: the white key answers beside an undrawn black key -----

DIL_TEST(R32Piano, white_key_under_a_missing_black_key)
{
    S s(opts());
    s.frames(2);
    // G9 is 80..100 dp; G#9 (128) would sit on its right edge.
    COMPARE(high_at(s, 90.0f, 30.0f), 127);
    COMPARE(high_at(s, 98.0f, 30.0f), 127);   // before: -1
    COMPARE(high_at(s, 99.5f, 30.0f), 127);   // before: -1
    COMPARE(high_at(s, 100.0f, 30.0f), -1);   // A9 is 129
    COMPARE(high_at(s, 80.0f, 30.0f), 126);   // F#9 is drawn
}

// ---- 2. PianoKeyboard: black keys on whole dp, noteAt as drawn ----------------

DIL_TEST(R32Piano, black_keys_on_whole_dp_and_hit_as_drawn)
{
    S s(opts());
    s.frames(2);
    // 333 / 14 = 23.79 a key; the C/D line at 24, half a black key 7: C# is 17..32.
    COMPARE((float)s->oddHalf(), 7.0f);
    float wx1 = -1.0f;
    s.call_with([&](P& p, const dil::Ctx& c) { wx1 = (float)p.fn_oddWhiteX(c, 1); });
    COMPARE(wx1, 24.0f);
    COMPARE(odd_at(s, 16.5f, 10.0f), 60);
    COMPARE(odd_at(s, 17.0f, 10.0f), 61);
    COMPARE(odd_at(s, 31.5f, 10.0f), 61);
    COMPARE(odd_at(s, 32.0f, 10.0f), 62);
    // White keys by their drawn edges: D ends at 48 (47.57 unrounded), F starts at 71 (71.36).
    COMPARE(odd_at(s, 47.6f, 90.0f), 62);   // before: E
    COMPARE(odd_at(s, 71.2f, 90.0f), 65);   // before: E
}

// ---- 3. Check groups: 3000 members, checked all at once ------------------------

DIL_TEST(R32Group, a_big_group_checks_all_with_one_state_change)
{
    S s(opts());
    auto t0 = std::chrono::steady_clock::now();
    s.frames(2);
    printf("  built 3000 + first frames: %.1f ms\n", ms_since(t0));
    COMPARE(s->bigState(), 0);
    s.call(&P::fn_resetBigChanges);

    t0 = std::chrono::steady_clock::now();
    s.call(&P::fn_bigCheckAll);
    const double check_ms = ms_since(t0);
    s.frames(2);
    printf("  checkAll of 3000: %.2f ms, checkState changes %d\n", check_ms, s->bigStateChanges());
    COMPARE(s->bigState(), 2);
    // Once, 0 to 2: it went through 1 (partly checked) when the group was
    // refreshed after each member.
    COMPARE(s->bigStateChanges(), 1);

    s.call(&P::fn_resetBigChanges);
    s.call(&P::fn_bigUncheckAll);
    s.frames(2);
    COMPARE(s->bigState(), 0);
    COMPARE(s->bigStateChanges(), 1);
}

DIL_TEST(R32Group, exclusive_group_still_keeps_one_and_shows_it)
{
    S s(opts());
    s.frames(2);
    VERIFY(s->ex1On());
    s.call(&P::fn_exPick3);
    s.frames(2);
    VERIFY(!s->ex1On());
    VERIFY(!s->ex2On());
    VERIFY(s->ex3On());
    VERIFY(s->exShows3());
}

DIL_TEST(R32Group, auto_exclusive_siblings_only_touch_their_own_row)
{
    S s(opts());
    s.frames(2);
    VERIFY(s->a1On());
    VERIFY(s->b1On());
    s.call(&P::fn_pickA2);
    s.frames(2);
    VERIFY(!s->a1On());
    VERIFY(s->a2On());
    VERIFY(s->b1On());   // another parent: left alone
    VERIFY(!s->b2On());
}

// ---- 4. Toast: shown, held and gone, with its layout kept ---------------------

DIL_TEST(R32Toast, a_toast_comes_and_goes)
{
    S s(opts());
    s.frames(2);
    dil::toast::show("Saved to a folder with a long enough name to wrap onto a second line, maybe", dil::toast::Short);
    s.frames(30);
    VERIFY(dil::toast::pending());
    s.frames(200);   // 2 s + the fade, at 60 frames a second
    VERIFY(!dil::toast::pending());
}
