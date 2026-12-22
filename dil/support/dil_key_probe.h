#pragma once

// A probe on the keys as the host got them, before DIL does anything with
// them -- for an app chasing "this key was ignored" or "that one came twice"
// (an app's F9 key log, 2026-11-23). One function, called on the frame
// thread for every key message the window gets: the ones routed, and the ones
// a KEY_DEBOUNCE dropped as a switch's bounce (`dropped`).
//
//     dil::keyprobe::set(+[](const dil::keyprobe::RawKey& k) { ... });
//
// Header only and no platform headers: an app sets it whatever it is built
// for. The Windows host reports to it (w32::key_message); a host that does
// not simply never calls.

#include <cstdint>

namespace dil {
namespace keyprobe {

struct RawKey
{
    uint32_t code     = 0;       // the platform's key code (Windows: the virtual key)
    bool     down     = false;
    bool     repeat   = false;   // the system's auto-repeat of a held key
    bool     dropped  = false;   // KEY_DEBOUNCE took it for a bounce: never routed
    uint32_t made_ms  = 0;       // when the system made the message (its own tick clock)
    uint32_t waited_ms = 0;      // how long it sat in the queue before it was handled
};

using Fn = void (*)(const RawKey&);

inline Fn& slot()
{
    static Fn fn = nullptr;
    return fn;
}

inline void set(Fn fn) { slot() = fn; }

inline void note(const RawKey& k)
{
    if (const Fn fn = slot())
        fn(k);
}

} // namespace keyprobe
} // namespace dil
