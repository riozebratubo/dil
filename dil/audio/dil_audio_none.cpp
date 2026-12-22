// dil::audio with no backend: a build for a platform with none (a plain host
// build of a test). Every open fails and says so; the mixer's offline mode
// still works, which is what the decode and player suites run on.

#include "dil/audio/dil_audio_backend.h"

namespace dil {
namespace audio {
namespace detail {

std::unique_ptr<Device> open_output(const StreamOptions&, const Callbacks&, std::string& error)
{
    error = "no audio backend in this build";
    return nullptr;
}

std::unique_ptr<Device> open_input(const StreamOptions&, const Callbacks&, std::string& error)
{
    error = "no audio backend in this build";
    return nullptr;
}

bool backend_available() { return false; }

} // namespace detail
} // namespace audio
} // namespace dil
