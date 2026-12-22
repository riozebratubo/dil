// DIL - HEIC, through the platform's own decoder.
//
// HEIC is HEVC inside HEIF, and HEVC is not something DIL carries a decoder
// for: every platform that photographs in HEIC decodes it already, under its
// own licences. So the file goes to the system and RGBA comes back:
//
//   Android  ImageDecoder, Android 9 (API 28) and later
//   Apple    ImageIO (iOS, macOS)
//   Windows  WIC, when the HEIF Image Extensions and the HEVC Video Extensions
//            from the Microsoft Store are installed
//   Linux    nothing: a HEIC there fails, saying so
//
// The picture comes back as it is meant to be seen: rotated and mirrored as
// the file says, colour straight (not premultiplied). Stills only -- an image
// sequence shows its primary picture.
//
// Opt-in: compiled only for an app that asks for IMAGE_HEIC in dil_app().
#pragma once

#include <stdint.h>
#include <stddef.h>

#include <string>
#include <vector>

namespace dil {

bool decode_heic(const uint8_t* data, size_t size, std::vector<uint8_t>& rgba,
                 int& width, int& height, std::string& error);

} // namespace dil
