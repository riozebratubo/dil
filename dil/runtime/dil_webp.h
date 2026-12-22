// DIL - a WebP decoder, DIL's own like the PNG, JPEG and GIF ones: the phone,
// the preview and dilc decode a picture identically.
//
// Lossy (VP8 key frames), lossless (VP8L), lossy with an alpha plane (ALPH,
// raw or VP8L-compressed, every filter), and the extended format's animations
// (ANIM / ANMF: frame offsets, blending, disposal). Pixels come out as libwebp
// makes them -- the same fancy chroma upsampling and the same fixed-point
// YUV-to-RGB -- so a picture looks here exactly as it does in a browser.
// Colour profiles (ICCP) and metadata (EXIF, XMP) are skipped, as browsers
// skip all but the profile.
//
// Opt-in: compiled only for an app that asks for IMAGE_WEBP in dil_app().
// dilc always has it, to read a packed .webp's size.
#pragma once

#include "dil/runtime/dil_frames.h"

#include <stdint.h>
#include <stddef.h>

#include <memory>
#include <string>
#include <vector>

namespace dil {

// "RIFF" .... "WEBP".
bool is_webp(const uint8_t* data, size_t size);

// What the container says, without decoding a pixel: the canvas, and how many
// frames there are (1 for a still). What dilc reads of a packed .webp.
bool webp_info(const uint8_t* data, size_t size, int& width, int& height, int& frames,
               std::string& error);

// The picture, RGBA, `width * height * 4` bytes -- or an animation's first
// frame. False leaves `error` saying what was wrong.
bool decode_webp(const uint8_t* data, size_t size, std::vector<uint8_t>& rgba,
                 int& width, int& height, std::string& error);

// The frames one at a time (a still is one frame). The reader points into
// `data` and does not copy it. Null, with `error` said, for a file it cannot
// read.
std::unique_ptr<FrameReader> open_webp(const uint8_t* data, size_t size, std::string& error);

} // namespace dil
