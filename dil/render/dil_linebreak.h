// DIL - where a line may break: the Unicode Line Breaking Algorithm (UAX #14),
// every rule, LB1 to LB31, with the default (untailored) behaviour -- checked
// against Unicode's LineBreakTest.txt (tests/text-layout/linebreak_dtest.cpp).
//
// Both of DIL's text paths ask it: the plain one (dil_font.cpp's wrap_word) and
// the complex one (dil_textcx.cpp). The class table is generated
// (dil_linebreak_tables.h, tests/text-layout/gen_linebreak.py).
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace dil {
namespace linebreak {

// Line_Break classes after LB1 (AI, SG, XX are AL; SA is CM or AL; CJ is NS).
enum Class : uint8_t
{
    BK, CR, LF, NL, SP, ZW, ZWJ, CM, WJ, GL, BA, HY, HH, NS, CL, CP, EX, SY, IS, OP, QU, B2, CB,
    IN, PR, PO, NU, AL, HL, ID, EB, EM, JL, JV, JT, H2, H3, RI, AP, AK, AS, VI, VF, BB,
};

// What the rules ask of a character beyond its class.
enum Flag : uint8_t
{
    kEastAsian = 1,      // East_Asian_Width F, W or H
    kPi        = 2,      // General_Category Pi (an opening quotation mark)
    kPf        = 4,      // General_Category Pf
    kPictUnassigned = 8, // Extended_Pictographic, and no character assigned yet
};

Class   class_of(char32_t c);
uint8_t flags_of(char32_t c);

enum Break : uint8_t
{
    kNone      = 0,   // no break here
    kAllowed   = 1,   // a line may break here
    kMandatory = 2,   // a line must break here (after a hard line break)
};

// out[i], for i in [0, n]: whether a line may or must break before cp[i].
// out[0] is kNone (LB2) and out[n] kMandatory (LB3).
void breaks(const char32_t* cp, size_t n, uint8_t* out);

} // namespace linebreak
} // namespace dil
