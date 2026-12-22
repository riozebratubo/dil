// DIL - deflate: DIL's own compressor, the writing half of what dil_png.cpp
// and dil/zip read.
//
//     std::vector<uint8_t> raw  = dil::deflate::compress(data, size);        // RFC 1951
//     std::vector<uint8_t> zlib = dil::deflate::zlib_compress(data, size);   // RFC 1950
//
// LZ77 over a 32 KB window (hash chains, one step of lazy matching) and a
// dynamic Huffman code per block, length-limited to 15 bits as the format
// requires; a block that would not shrink is stored instead. `level` trades
// time for size: 1 looks at few earlier matches, 9 at many; 0 stores. What
// PNG and zip writers need, and nothing a general zlib offers beyond that (no
// streaming, no presets, no dictionary).
//
// Its own translation unit: an app that writes no PNG or zip links none of it.
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace dil {
namespace deflate {

// Raw deflate (no header): what a zip entry stores.
std::vector<uint8_t> compress(const uint8_t* data, size_t size, int level = 6);

// One part of a deflate stream given a part at a time, for input too big to
// hold whole (a file streamed into a zip). The parts' outputs, one after
// another, are a single raw deflate stream; only the part with `last` set
// ends it. Each part is compressed on its own -- no match reaches back into
// the part before -- which costs a little size at parts of a few MB.
std::vector<uint8_t> compress_part(const uint8_t* data, size_t size, int level, bool last);

// zlib's framing around it -- the 2-byte header and the Adler-32 of the data:
// what a PNG's IDAT holds.
std::vector<uint8_t> zlib_compress(const uint8_t* data, size_t size, int level = 6);

uint32_t adler32(const uint8_t* data, size_t size, uint32_t seed = 1);

} // namespace deflate
} // namespace dil
