// DIL - a JPEG decoder, written the way dil_png.cpp was: DIL's own, so that the
// phone, the preview and dilc all decode a picture identically.
//
// Baseline sequential DCT (SOF0 and SOF1) and progressive DCT (SOF2), Huffman
// coded, eight bits a sample, one to four components, any sampling factors,
// restart markers, and the APP14 Adobe transform flag for CMYK and YCCK.
// Arithmetic coding, twelve-bit samples and the lossless and hierarchical modes
// are refused with a message that says so rather than decoded wrongly.
//
// Its own translation unit, so a screen that shows no JPEG links none of it.
#pragma once

#include <stdint.h>
#include <stddef.h>

#include <string>
#include <vector>

namespace dil {

// The first bytes of a JPEG: SOI.
bool is_jpeg(const uint8_t* data, size_t size);

// RGBA, eight bits a channel, `width * height * 4` bytes. False leaves `error`
// saying what was wrong with it.
//
// `max_w` and `max_h` greater than 0 ask for the picture no smaller than that:
// the decoder then inverse-transforms each 8x8 block to 4x4, 2x2 or 1x1 as it
// goes, each sample the average of the samples it stands for -- a box filter,
// with no ringing, as libjpeg's reduced transforms are -- and never builds the
// full-size picture, which is both faster and smaller than decoding it whole and
// shrinking it. What comes out is the smallest of 1/1, 1/2, 1/4 and 1/8 that
// still covers the size asked for, rounded up; a picture is never enlarged. A
// size of 0 on one axis leaves that axis unasked: `max_w = 200, max_h = 0` is
// "at least 200 wide". Chroma that is subsampled on both axes by two (4:2:0)
// is transformed at twice the luma's density, so it needs no upsampling.
//
// A progressive file needs every coefficient of the picture until its last scan
// has been read, two bytes a sample, whatever it is shrunk to.
bool decode_jpeg(const uint8_t* data, size_t size, std::vector<uint8_t>& rgba,
                 int& width, int& height, std::string& error,
                 int max_w = 0, int max_h = 0);

} // namespace dil
