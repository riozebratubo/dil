// dil::audio's backends: what each platform file (dil_audio_win32.cpp,
// dil_audio_aaudio.cpp, dil_audio_opensl.cpp, dil_audio_apple.mm,
// dil_audio_linux.cpp, dil_audio_none.cpp) defines, and what dil_audio.cpp
// builds Out and In on. Not for apps.
#pragma once

#include "dil/audio/dil_audio.h"

#include <atomic>
#include <cstdint>
#include <memory>
#include <string>

namespace dil {
namespace audio {
namespace detail {

// What the backend calls on its audio thread. `render` fills `frames`
// interleaved frames of the device's own channel count; `capture` hears them.
// dil_audio.cpp adapts the channel count to what the app asked for.
struct Callbacks
{
    void (*render)(void* user, float* out, int frames, int channels)        = nullptr;
    void (*capture)(void* user, const float* in, int frames, int channels)  = nullptr;
    // A device change moved the stream: the numbers in `g` are the new ones.
    // Called on whichever thread reopened it, before the callback runs again.
    void (*moved)(void* user, const Granted& g)                              = nullptr;
    void* user = nullptr;
};

class Device
{
public:
    virtual ~Device() = default;
    // The device's own numbers: rate, its channel count, the buffer.
    virtual Granted  granted() const = 0;
    virtual void     start() = 0;
    virtual void     stop()  = 0;
    // Underruns on output, overruns on input, as the platform counts them.
    virtual uint64_t glitches() const = 0;
};

// Each opens the default device, started. Null with `error` set when it
// cannot. `want.channels` is a wish: the backend may grant the device's own
// count and leave the conversion to the caller.
std::unique_ptr<Device> open_output(const StreamOptions& want, const Callbacks& cb, std::string& error);
std::unique_ptr<Device> open_input(const StreamOptions& want, const Callbacks& cb, std::string& error);

// Whether a device can be opened at all in this build (a stub says no).
bool backend_available();

// Focus, per platform: dil_audio_focus_*.cpp. `notify` is called from any
// thread with a focus::Change; the front end posts it to the frame thread.
// `usage` is the mixer's Usage: 0 media, 1 alarm (the attributes the request carries).
bool focus_request(void (*notify)(int change), int usage);
void focus_abandon();

// What callback_rate() answers on this thread: the mixer's offline render
// sets it, as the stream trampolines do.
void set_callback_rate(int rate);

// Shared by the backends: the samples a callback writes, clamped, and the
// numbers they count with.
inline float clamp_sample(float s)
{
    return s > 1.0f ? 1.0f : (s < -1.0f ? -1.0f : s);
}

} // namespace detail
} // namespace audio
} // namespace dil
