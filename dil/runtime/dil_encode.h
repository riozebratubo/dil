// DIL - image encoders: PNG and baseline JPEG, DIL's own, the writing half of
// dil_png.cpp and dil_jpeg.cpp.
//
//     std::vector<uint8_t> png  = dil::encode_png(rgba, w, h);
//     std::vector<uint8_t> jpeg = dil::encode_jpeg(rgba, w, h, 90);
//     dil::write_image_file("shot.png", rgba, w, h);   // by the extension
//
// The pixels are straight (not premultiplied) RGBA, 8 bits a channel, rows top
// to bottom with no padding. PNG keeps the alpha (colour type 6), picks a row
// filter per row by the smallest sum of absolute differences, as libpng does
// by default, and deflates with dil_deflate.h. JPEG is baseline, 4:2:0,
// JFIF, the standard Annex K tables scaled by `quality` (1..100) as the IJG
// library scales them; alpha is dropped over white, as a JPEG has none.
//
// Each encoder is its own translation unit.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace dil {

std::vector<uint8_t> encode_png(const uint8_t* rgba, int w, int h, int level = 6);
std::vector<uint8_t> encode_jpeg(const uint8_t* rgba, int w, int h, int quality = 90);

// Encoded by the file's extension (.png; .jpg or .jpeg) and written. False
// when the extension is neither, or the file cannot be written.
bool write_image_file(const std::string& path, const uint8_t* rgba, int w, int h, int jpeg_quality = 90);

} // namespace dil
