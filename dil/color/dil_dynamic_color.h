// dil::color -- Material 3's dynamic colour: a whole colour scheme made from
// one seed colour, as Android makes one from the wallpaper.
//
// A C++ translation of Google's Material Color Utilities (the Java library's
// dynamiccolor and palettes packages, on the C++ port's HCT core in
// dil/third_party/mcu), so a scheme made here is the one the library makes:
// the same variants, the same contrast levels, and both colour specs -- 2021's,
// Android 12's Material You, and 2025's, Material 3 Expressive's.
// tools/materialyou/scheme-check.ps1 holds it to the Java library, role by
// role.
//
// The Material You style (dil/controls/materialyou) is the one user: its Theme
// reads each role through theme_role(), which also knows the colours an
// Android 12+ phone hands over (dil::screen's dynamic colours) and prefers
// them. An app may call make_scheme() itself -- a picture's own colours for a
// screen of its own -- and pays for this translation unit only if it does.
//
// Colours are 0xAARRGGBB here, the library's (and Android's) packing -- not
// dil::Color's 0xAABBGGRR. to_dil() and from_dil() convert.
#pragma once

#include <stdint.h>

#include "dil/color/dil_color_roles.h"

namespace dil {
namespace color {

// How far from the seed a scheme wanders: Android's "Wallpaper & style"
// choices and the library's. The numbers are the Theme's `variant` values.
enum class Variant : int
{
    TonalSpot  = 0,   // Android's default: calm, the seed's hue at low chroma
    Neutral    = 1,   // almost grey
    Vibrant    = 2,   // the seed's hue at high chroma
    Expressive = 3,   // hues rotated away from the seed
    Fidelity   = 4,   // the seed itself as primary container
    Content    = 5,   // like Fidelity, for colours taken from a picture
    Monochrome = 6,   // greys only
    Rainbow    = 7,   // neutral surfaces, playful accents
    FruitSalad = 8,   // hues rotated a long way
};

// Which rules turn palettes into roles. Spec2025 is Material 3 Expressive's
// (Android 16); it covers TonalSpot, Neutral, Vibrant and Expressive, and any
// other variant falls back to 2021's, as the library does.
enum class Spec : int
{
    Spec2021 = 2021,
    Spec2025 = 2025,
};

// Every role of one scheme, 0xAARRGGBB, indexed by Role.
struct Scheme
{
    uint32_t argb[kRoleCount];
    uint32_t operator[](Role r) const { return argb[(int)r]; }
};

// The scheme `seed` makes. `contrast` runs from -1 (reduced) through 0
// (standard), 0.5 (medium) to 1 (high); anything outside is clamped.
Scheme make_scheme(uint32_t seed_argb, Variant variant, bool dark, double contrast, Spec spec);

// The snake_case name of a role, "primary_container", and back: -1 for a name
// that is none.
const char* role_name(Role r);
int         role_index(const char* name);

// A variant by name, as the Material You Theme's `variant` spells it:
// "tonalSpot", "neutral", "vibrant", "expressive", "fidelity", "content",
// "monochrome", "rainbow", "fruitSalad" -- case and underscores ignored, so
// "TONAL_SPOT" is the same. Anything else is TonalSpot.
int variant_index(const char* name);

// A scheme from an Android 12/13 phone's five system palettes (accent1..3,
// neutral1..2, each at Android's 13 steps: 0, 10, 50, 100, 200 .. 900, 1000, so
// tone 100 first and tone 0 last). The palettes' hues and chromas are read
// back from their middle step and the roles laid on them with `spec`'s rules,
// which is what the system itself did from its seed.
Scheme scheme_from_palettes(const uint32_t palettes[5][13], bool dark, double contrast, Spec spec);

// What the Material You Theme reads: one role of the scheme its inputs make.
//
// `use_system`: an Android 12+ phone's own colours, when it handed some over
// (dil::screen::dynamic_colors()) -- the roles themselves from Android 14 on,
// else a scheme laid on its palettes -- and otherwise the seed's. The last few
// schemes made are kept, so the fifty-odd roles of one Theme cost one scheme,
// and so do those of a few Themes read in turn (a light page, a dark sheet).
// `seed` and the result are dil::Color packing (0xAABBGGRR).
uint32_t theme_role(int role, uint32_t seed, int variant, double contrast, bool dark,
                    int spec, bool use_system);

inline uint32_t to_dil(uint32_t argb)
{
    return (argb & 0xFF00FF00u) | ((argb >> 16) & 0xFFu) | ((argb & 0xFFu) << 16);
}
inline uint32_t from_dil(uint32_t abgr) { return to_dil(abgr); }   // the swap is its own inverse

} // namespace color
} // namespace dil
