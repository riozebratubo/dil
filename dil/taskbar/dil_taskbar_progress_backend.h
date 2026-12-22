// What each dil::taskbar_progress backend implements (dil_taskbar_progress_win32.cpp,
// _linux.cpp, _macos.mm, _none.cpp). dil_taskbar_progress.cpp keeps the
// state machine and hands each change here.
#pragma once

namespace dil {

struct WindowState;

namespace taskbar_progress {
namespace detail {

enum class Mode : int
{
    None,            // no bar
    Indeterminate,   // start(), no value yet
    Normal,
    Paused,
    Error,
};

struct State
{
    Mode   mode  = Mode::None;
    double value = 0.0;   // 0..100; 100 for a pause or error shown while indeterminate
};

bool available();

// Shows `s` on the button of `w` (&dil::main_window() for the app's own).
// Backends with one icon for the app ignore `w`.
void apply(const WindowState* w, const State& s);

// `w` is going away: forget anything kept for it (Windows' per-button state).
void forget(const WindowState* w);

// dil_taskbar_progress.cpp's: what `w` shows now (Mode::None when nothing
// was asked of it), for a backend that has to show it again by itself.
State current(const WindowState* w);

} // namespace detail
} // namespace taskbar_progress
} // namespace dil
