// DIL's inflate: raw DEFLATE (RFC 1951), the decompressor under the PNG decoder
// and under dil/zip's archive reader.
//
// One implementation for both, written rather than pulled in for the reason the
// PNG decoder was: dilc on the build machine, the app on the phone and the
// preview on Windows have to read the same bytes the same way, and Windows
// ships no zlib.
//
// A table-driven Huffman decoder over a 64-bit bit buffer. A book's chapters
// are megabytes, so the bit-at-a-time walk this file replaced was too slow to
// open one.
//
// Its own translation unit, so an app that decodes no PNG and opens no archive
// links none of it.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include <vector>

namespace dil {

// Inflates the deflate stream `data[0, size)` into `out`, which is cleared
// first. (A zlib stream is a two-byte header, a deflate stream and an Adler-32:
// hand this the part in the middle.)
//
// `size_hint` is what the output is expected to come to, when the caller knows
// -- an archive's directory says, a PNG's dimensions say -- and reserves it in
// one go. `max_out`, when it is not 0, is a ceiling: a stream that would
// inflate to more fails instead of growing, which is what keeps a hostile
// archive from asking for the whole address space.
//
// False for a stream that is malformed, truncated, or over `max_out`; `out` is
// then unspecified. `used`, if given, is how many input bytes the stream took.
bool inflate(const uint8_t* data, size_t size, std::vector<uint8_t>& out,
             size_t size_hint = 0, size_t max_out = 0, size_t* used = nullptr);

} // namespace dil
