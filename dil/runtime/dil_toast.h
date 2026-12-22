// DIL - toasts: Android's android.widget.Toast, drawn by DIL.
//
//     dil::toast::show("Saved");                        // C++, from any thread
//     Toast.show("Saved"); Toast.show("Saved", Toast.Long)   // a .dil handler
//
// A short message at the bottom centre of the screen, over everything --
// popups, dialogs, the keyboard's room -- that takes no touch and goes by
// itself. They queue, as Android's do: one is shown at a time, for its
// duration, and the next waits for it to leave. Short is 2 s and Long 3.5 s,
// Toast.LENGTH_SHORT and LENGTH_LONG.
//
// Drawn in the style's toast look -- the Theme's toast* knobs, which each
// shipped style's theme hands over through set_look_source() -- and, with no
// Theme at all, as Android's system toast is: a dark grey rounded box with
// light text, 24 dp above the bottom of the room the screen has (the
// navigation bar stays clear; an edge-to-edge screen's safe area too), in the
// UI face. A screen that wants toasts in a place of its own writes a
// ToastManager (dil/controls/common/toast_manager.dil) with the same queue and
// look. Each new toast is said by a screen reader (take_announcement()).

#pragma once

#include <stdint.h>
#include <string>

namespace dil {

struct Ctx;

namespace toast {

enum Duration
{
    Short = 0,   // 2 s
    Long  = 1,   // 3.5 s
};

// Queues one. Any thread: what a network callback says is shown in the next
// frame. An empty text is ignored.
void show(const std::string& text, int duration = Short);

// Whether one is on screen or waiting.
bool pending();

// Drops the one showing and every one waiting.
void cancel_all();

// Draws the one showing, fading it in and out, and asks for the frames that
// takes. Called by dil::end() after everything else is drawn.
void paint(const Ctx& c);

// How a toast is drawn, in dp; colours 0xAABBGGRR as dil::Color::u32() packs
// them. The defaults are Android's system toast.
struct Look
{
    uint32_t fill    = 0xE6323232u;   // the grey at 0.9
    uint32_t ink     = 0xFFFFFFFFu;
    float    text_dp = 14.0f;
    float    radius  = 24.0f;
    float    min_h   = 48.0f;
    float    pad_h   = 16.0f;
    float    pad_v   = 12.0f;
    float    bottom  = 24.0f;         // above the room's bottom (and the safe area)
};

// Where the look comes from: a function asked at each paint, so a theme flip
// (dark, light) shows in the next toast frame. A style's theme.dil registers
// one from its toast* knobs at static init; none is the defaults. Returns
// true, for a static initializer to keep.
using LookSource = void (*)(Look& look);
bool set_look_source(LookSource source);

// The look a toast is drawn with now: the source's, or the defaults.
Look look();

// The text of a toast that came on screen since the last call, for a screen
// reader to say (dil::a11y::rebuild() puts it in Change::announce); "" for
// none. post_announcement() is what paint() hands it with. Frame thread.
//
// These four live in dil.cpp, not dil_toast.cpp: a theme registering its look
// and dil_a11y reading what to say link no toast code.
void        post_announcement(const std::string& text);
std::string take_announcement();

} // namespace toast
} // namespace dil
