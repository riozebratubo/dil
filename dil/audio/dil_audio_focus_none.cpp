// Audio focus where the platform has none (Windows, macOS, Linux): a request
// is granted and nothing is ever heard.

#include "dil/audio/dil_audio_backend.h"

namespace dil {
namespace audio {
namespace detail {

bool focus_request(void (*)(int), int) { return true; }
void focus_abandon() {}

} // namespace detail
} // namespace audio
} // namespace dil
