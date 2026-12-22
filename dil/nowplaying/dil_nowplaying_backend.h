// What each dil::nowplaying backend implements, and what the shared half
// (dil_nowplaying.cpp) gives it.
//
// A backend reads on a thread of its own and hands every reading to
// publish(); the shared half compares it with the last, keeps it, and posts
// on_change to the frame thread when something but the position moved.
#pragma once

#include "dil/nowplaying/dil_nowplaying.h"

namespace dil {
namespace nowplaying {
namespace detail {

// --- the backend's -----------------------------------------------------------

bool backend_available();
// Starts the reading thread. False when it cannot.
bool backend_start();
// Stops it and waits for it; no publish() after it returns.
void backend_stop();
// Wakes the thread to read again now (options changed).
void backend_wake();
bool backend_send(Command c);

// --- the shared half's (any thread) ---------------------------------------

void     publish(Snapshot s);
Options  options();
Snapshot last();

// Whether two readings name the same track of the same program (a cover read
// for one can be carried to the next reading of it).
bool same_track(const Snapshot& a, const Snapshot& b);

} // namespace detail
} // namespace nowplaying
} // namespace dil
