// DIL - the Unicode Bidirectional Algorithm (UAX #9): which way each character
// of a paragraph runs, and in what order a line of it is drawn.
//
// Opt-in: compiled only into an app that lists `TEXT bidi` (dil/cmake/dil_text.cmake)
// and defines DIL_TEXT_BIDI. It knows nothing of fonts; dil_font.cpp's complex-text
// path, the text editors and the tests all sit on it.
//
//     uint8_t level[n];
//     dil::bidi::resolve(text, n, dil::bidi::kAuto, false, level);   // P2-I2
//     dil::bidi::line_levels(text, n, level, from, to, para, out);   // L1
//     dil::bidi::reorder(out, to - from, visual);                    // L2
//
// Checked against Unicode's own BidiCharacterTest.txt (tests/text-layout/bidi-dtest.ps1).
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace dil {
namespace bidi {

enum Class : uint8_t
{
    L, R, AL, EN, ES, ET, AN, CS, NSM, BN, B, S, WS, ON,
    LRE, LRO, RLE, RLO, PDF, LRI, RLI, FSI, PDI,
};

Class class_of(char32_t cp);

// The character that stands for `cp` when it is drawn at an odd level (a
// bracket's other hand), or 0 when it has none.
char32_t mirror(char32_t cp);

// Whether the character is strongly right to left (R or AL).
inline bool is_rtl_class(Class c) { return c == R || c == AL; }

// The paragraph direction asked for.
constexpr int kLtr = 0, kRtl = 1, kAuto = -1;

// Embedding levels of one paragraph, P2 to I2. `dir` is kLtr, kRtl, or kAuto for
// the first strong character (`fallback_rtl` when there is none). Writes n levels
// (formatting characters and BN take the level of the character before them) and
// returns the paragraph level, 0 or 1. n is at most about 2^24.
uint8_t resolve(const char32_t* text, size_t n, int dir, bool fallback_rtl, uint8_t* levels);

// L1 for the line [from, to) of the paragraph: trailing white space and isolate
// formatting characters, and any before a separator, go back to the paragraph
// level. Writes to - from levels into `out`.
void line_levels(const char32_t* text, size_t n, const uint8_t* levels, size_t from, size_t to,
                 uint8_t para_level, uint8_t* out);

// L2: `visual[i]` is the index, within the line, of the character shown at
// position i from the left.
void reorder(const uint8_t* levels, size_t count, uint32_t* visual);

// The first strong direction of the text, as P2 and P3 find it: 0 left to right,
// 1 right to left, -1 when there is none.
int first_strong(const char32_t* text, size_t n);

} // namespace bidi
} // namespace dil
