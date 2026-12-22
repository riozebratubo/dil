// The optional formats' entry points, each defined in its own file and
// compiled only with its AUDIO keyword (dil/cmake/dil_audio.cmake). Not for apps.
#pragma once

#include "dil/audio/dil_audio.h"

namespace dil {
namespace audio {
namespace detail {

std::unique_ptr<Decoder> open_mp3(std::unique_ptr<Reader> r, std::string& error);    // dil_audio_mp3.cpp
std::unique_ptr<Decoder> open_ogg(std::unique_ptr<Reader> r, std::string& error);    // dil_audio_ogg.cpp
std::unique_ptr<Decoder> open_flac(std::unique_ptr<Reader> r, std::string& error);   // dil_audio_flac.cpp
std::unique_ptr<Decoder> open_opus(std::unique_ptr<Reader> r, std::string& error);   // dil_audio_opus.cpp

} // namespace detail
} // namespace audio
} // namespace dil
