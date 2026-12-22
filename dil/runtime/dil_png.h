// DIL's PNG decoder.
//
// Written rather than pulled in, because the same bytes have to decode to the
// same pixels in three places: dilc on the build machine, the app on the phone,
// and the preview on Windows. The NDK ships zlib and Windows does not, so a
// dependency would have meant two different decoders and a class of bug that
// only shows on one of them.
//
// It reads every PNG the specification describes: grey at 1, 2, 4, 8 or 16
// bits, a palette at 1 to 8, RGB, grey+alpha and RGBA at 8 or 16, Adam7
// interlaced or not, with tRNS -- what a picture from the web can be, not only
// the 8-bit UI assets it was first written for (review 2026-11-02i: a 4-bit
// palette from pngquant, a 16-bit export or an interlaced one refused to show).
// 16-bit samples are rounded to 8, round(v / 257). A file
// that is not a PNG, or a damaged one, is refused by name rather than
// half-decoded.
//
// Its own translation unit, so an app whose images are all decoded at build time
// never links it.
#pragma once

#include <stdint.h>

#include <string>
#include <vector>

namespace dil {

// Decodes into 8-bit RGBA, four bytes per pixel, top row first.
//
// Returns false and leaves `out` empty if the data is not a PNG this can read;
// `error` then says what was wrong, in words meant for whoever wrote the .dil.
bool decode_png(const uint8_t* data, size_t size, std::vector<uint8_t>& out,
                int& width, int& height, std::string& error);

} // namespace dil
