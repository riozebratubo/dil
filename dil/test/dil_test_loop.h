#pragma once

// The host's side of a test program: what a suite gets from a running
// event loop and a wait. pump() is one turn of the frame loop's C++ half
// -- the frame tasks (dil::net completions, the frame-task hooks), the due
// dil::after timers and the dil::post()ed work -- without building a frame.
//
// These run on real time, for tests whose answers come from threads (a fake
// network, a worker pool). A screen's own clock is virtual.

#include <functional>

namespace dil {
namespace test {

// One turn: posted work, frame tasks, due timers, posted work again.
void pump();

// Pumps for `ms` milliseconds.
void wait(int ms);

// Pumps until `done()` or `timeout_ms` has passed; true if it came true.
//
// Inside a TestCase (a .test.dil's tryCompare/tryVerify, which dilc compiles
// to this) each turn also runs one of the TestCase's frames, as
// tryCompare processes events while it waits: an animation, a Timer or a
// binding the test is waiting on moves on the TestCase's virtual clock. It
// gives up only once both clocks -- the virtual one, and real time for an
// answer coming from a thread -- have passed `timeout_ms`.
bool wait_until(const std::function<bool()>& done, int timeout_ms = 5000);

// The frame wait_until() runs each turn, its virtual time after it in `now`;
// a TestCase sets it for its own run (dil_test_case.cpp), null clears it.
using FramePump = void (*)(void* user, double* now);
void set_frame_pump(FramePump pump, void* user);

} // namespace test
} // namespace dil
