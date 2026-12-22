#pragma once

// State that a DIL screen binds to.
//
// It lives in its own header because generated code includes it directly --
// ui/main_screen.dil has a `native { }` block that pulls this in, and its
// `bind "app::state.frames"` reads the field below. Keeping it out of main.cpp's
// anonymous namespace is the whole point: `bind` needs a name the generated
// translation unit can also see.

namespace app {

struct State
{
    // Frames the host has drawn. The host draws only when
    // something changes, so this stands still while the screen does -- and
    // a screen reads it without waking anything up.
    int frames = 0;
};

extern State state;

} // namespace app
