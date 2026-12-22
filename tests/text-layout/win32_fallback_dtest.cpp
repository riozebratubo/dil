// Windows' last-resort faces for CJK (review 2026-11-07): fallback_face() sent only
// U+3000-30FF and U+3400-9FFF to the CJK files, so the enclosed letters (U+3231),
// the compatibility squares (U+33A1), Bopomofo (U+3105) and the radicals had no face
// at all and drew as nothing. Android's table already took the whole U+2E80-9FFF run.
//
//   .\tests\text-layout\win32-fallback-dtest.ps1
#include "win32-fallback-probe.dil.h"   // dtest-run.ps1 wants a probe; this test draws nothing

#include "dil/render/dil_font.h"
#include "dil/render/dil_font_detail.h"
#include "dil/support/dil_desktop.h"
#include "dil/test/dil_test.h"

#include <stdio.h>

#include <string>

DIL_TEST(Win32Fallback, cjk_symbols_have_a_face)
{
#if !defined(_WIN32)
    DIL_SKIP("Windows' font files: run on Windows");
#else
    dil::desktop::use_system_fallback_fonts();
    dil::font::Face* latin = dil::font::load_file("C:/Windows/Fonts/segoeui.ttf");
    if (!latin)
        DIL_SKIP("no Segoe UI");
    VERIFY(!dil::font::has_glyph(latin, 0x33A1));   // the point: Segoe UI lacks them
    // Asked first, with no CJK face loaded yet: a face loaded for kana has U+33A1 and U+3231
    // too, and every loaded face is searched before the fallback is.
    const char32_t cps[] = { 0x33A1, 0x3231, 0x2E80, 0x3105 };   // m-squared, (stock), a radical, Bopomofo B
    std::string missing;
    for (char32_t cp : cps)
        if (!dil::font::has_glyph(dil::font::detail::face_for_cp(latin, cp), cp))
        {
            char hex[16];
            snprintf(hex, sizeof hex, " U+%04X", (unsigned)cp);
            missing += hex;
        }
    // Kana always had a face: without one, this machine has no CJK font to find.
    if (!dil::font::has_glyph(dil::font::detail::face_for_cp(latin, 0x3042), 0x3042))
        DIL_SKIP("no CJK font installed");
    if (!missing.empty())
        FAIL(("no face for" + missing).c_str());
#endif
}
