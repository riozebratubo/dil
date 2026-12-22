#pragma once

// dil::SerialWorker -- one owned thread, a posted-task queue, and an optional
// periodic tick on that same thread. What EmbeddedManager's
// A thread, a condition and a 20 Hz flush would do: something that must not
// block the frame thread (a BLE write, a call into an audio engine that can
// take a moment) and, alongside it, a steady tick that paces a coalesced
// batch of writes. Checked first against dil::post (dil_after.h, frame thread
// only, no thread of its own) and the JNI thread bridge (support/dil_jni.h,
// one fixed thread already running Java, not a general worker) -- neither
// covers "my own thread, my own queue".
//
//     dil::SerialWorker io;
//     io.tick(50, [] { ctrl->flush_writes(); });   // every 50ms, on io's thread
//     io.post([frame] { link->send(frame); });     // queued, runs in order
//
// A task and a tick firing both run on the worker's own thread, never the
// frame thread, interleaved in the order they became due; queued tasks always
// go before a tick that falls due at the same moment. To touch a screen, a
// model or a global from inside one, call dil::post() (dil_after.h), which
// hands a callback to the frame thread the way a dil::net completion does.
//
// The thread is started lazily, on the first post() or tick(), and stopped by
// the destructor (or by stop()), which drops whatever is still queued rather
// than running it out. Not copyable: one thread, one queue.

#include <functional>
#include <memory>

namespace dil {

class SerialWorker
{
public:
    SerialWorker();
    ~SerialWorker();

    SerialWorker(const SerialWorker&)            = delete;
    SerialWorker& operator=(const SerialWorker&) = delete;

    // Queued to run on the worker's own thread, in the order posted.
    void post(std::function<void()> fn);

    // Runs fn every ms milliseconds (at least 1) on the worker's own thread,
    // first firing roughly ms from now. One recurring tick at a time; a
    // second call replaces the first, keeping its own queued tasks.
    void tick(int ms, std::function<void()> fn);

    // Stops the recurring tick, if any. Tasks already queued still run.
    void cancel_tick();

    // Stops the thread and joins it, dropping anything still queued or due.
    // Safe to call more than once, and safe from a task running on the
    // worker itself (it will finish first; stop() does not self-join). From a
    // task, the worker may also be destroyed: the thread lets go of it once
    // that task returns.
    void stop();

private:
    struct State;
    static void run_(std::shared_ptr<State> s);   // the worker thread's whole life; see the .cpp
    std::shared_ptr<State> state_;                 // shared with the thread, which may outlive us
};

} // namespace dil
