#pragma once

// DIL Test, layer 4: picture checks. See DIL Test.
//
//     dil::test::Bitmap shot = s.grab();
//     VERIFY(shot.matches("golden/counter_1.png"));
//     VERIFY(s.grab("#card").matches("golden/card_dark.png", dil::test::MatchOptions{ 0.02, 20 }));
//
// grab() needs an offscreen GL context, made once per process (a hidden
// window on the desktop, WGL; an EGL pbuffer surface on Android) and kept
// current for the rest of it -- there is no second one to switch to and
// nothing else in a test process draws. Screen<T> makes it before its first
// frame (prepare_grab_context()), so the glyph atlas and images have their
// textures from the start and the first picture of a process has its text.
//
// A missing golden/ directory is made: the first -update-goldens of a suite,
// and the .actual.png a missing golden leaves, both land.
//
// matches() compares a per-pixel colour distance (0..1, over the four
// straight-alpha channels, so a fully transparent pixel always matches
// another) against `tolerance`; up to `max_px` pixels beyond that still
// pass, to absorb GPU antialiasing differences between runs and machines.
// `-update-goldens` (dil_test.h's runner option, dil::test::update_goldens())
// writes the grab as the golden instead of comparing, for when a change is
// intended; the result is reviewed in git like any other file. On a mismatch,
// or a missing or wrongly-sized golden, "<golden stem>.actual.png" (and, when
// there was something to diff against, "....diff.png": red over a faded copy
// of the golden) are written beside the golden and their paths logged
// (dil::log_error, tag "dil::test") -- the VERIFY/EXPECT that wraps matches()
// only ever says which call failed; this says why.

#include "dil/render/dil_draw.h"
#include "dil/runtime/dil.h"   // Rect

#include <cstdint>
#include <string>
#include <vector>

namespace dil {
namespace test {

struct MatchOptions
{
    double tolerance = 0.02;   // 0..1 per pixel; 0 needs an exact match
    int    max_px    = 0;      // pixels allowed past `tolerance` before it fails
};

struct Bitmap
{
    int                  w = 0, h = 0;
    std::vector<uint8_t> rgba;   // straight alpha, 4 bytes/px, rows top to bottom

    bool ok() const { return w > 0 && h > 0 && !rgba.empty(); }

    bool matches(const std::string& golden_path, const MatchOptions& opts = MatchOptions{}) const;

    // Just the region `r` (screen px, as Found::rect() already returns --
    // dil_test_find.h) covers, clamped to this bitmap. What Screen<T>::grab()
    // uses for grab("#card"): the whole screen is grabbed once and this crops
    // it, rather than re-measuring the item on its own -- what a golden of
    // "#card" then shows is exactly what a user would see there, including
    // anything drawn over it.
    Bitmap crop(const Rect& r) const;
};

// Renders `dl` (already built this frame, `w` x `h` screen px) offscreen and
// reads it back. An empty (not ok()) Bitmap if the context could not be made
// or the render failed -- logged once, not on every call.
Bitmap grab_draw_list(const DrawList& dl, int w, int h);

// Makes the offscreen context now, if it is not made yet, without logging
// anything when there is none (the first grab_draw_list() then says so).
// Screen<T> and a TestCase call it before their first frame: a frame built
// before the context exists records its text against atlas pages that have
// no texture yet, which is how the first picture of a process lost its text.
bool prepare_grab_context();

namespace detail {
// dil_test_grab.cpp hands prepare_grab_context() to prepare_screen()
// (dil_test_screen.cpp) from a static initializer, so a program built
// without dil_test_grab.cpp -- it never grabs -- still links.
void register_grab_context(bool (*prepare)());
} // namespace detail

} // namespace test
} // namespace dil
