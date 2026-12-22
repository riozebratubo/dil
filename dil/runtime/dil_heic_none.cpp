// DIL - HEIC where the platform has no decoder for it (Linux). See dil_heic.h.
//
// DIL carries no HEVC decoder of its own (dil_image_formats.cmake says why), and
// a Linux desktop guarantees none: a HEIC fails, saying so.

#include "dil/runtime/dil_heic.h"

namespace dil {

bool decode_heic(const uint8_t*, size_t, std::vector<uint8_t>& rgba, int& width, int& height,
                 std::string& error)
{
    rgba.clear();
    width = height = 0;
    error = "a HEIC is decoded by the platform, and this one has no decoder for it";
    return false;
}

} // namespace dil
