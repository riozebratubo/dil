// For a probe that tests\regress\dtest-run.ps1 -Bundle links into one exe with
// others: what the probe changes of the whole process, put back when its suite
// ends, so the probe linked after it starts as it would in an exe of its own.
//
// The text state is the one that matters: a raw-cl probe has no bundled font
// (dil_test_fonts.cpp is not linked), so its Screens draw with whatever
// font::set_default() last set -- nothing at all in an exe of its own. A probe
// that sets a face (Open Sans at 14 px, say) or an app font names its suite:
//
//     DIL_TEST_SUITE_HOOKS(SdfText, dtest_bundle::save_fonts, dtest_bundle::restore_fonts, nullptr, nullptr);
//
// The faces it loaded stay loaded (nothing unloads one); only which is the
// default, and the app font, go back.
#pragma once

#include "dil/render/dil_font.h"

#include <string>

namespace dtest_bundle {

struct FontState
{
    dil::font::Face* face   = nullptr;
    float            px     = 0.0f;
    std::string      family;
    float            app_dp = 0.0f;
};

inline FontState& saved()
{
    static FontState s;
    return s;
}

inline void save_fonts()
{
    FontState& s = saved();
    s.face   = dil::font::default_face();
    s.px     = dil::font::default_size();
    s.family = dil::font::app_family();
    s.app_dp = dil::font::app_size();
}

inline void restore_fonts()
{
    const FontState& s = saved();
    dil::font::set_default(s.face, s.px);
    dil::font::set_app_font(s.family.c_str(), s.app_dp);
}

} // namespace dtest_bundle
