// The repository's Roboto Flex for these suites' pictures. dtest-run.ps1
// builds with cl.exe directly, without dil_add_test()'s embedded fonts, so a
// screen would measure and draw its text as nothing. Loaded from the files
// before the first screen; Screen then keeps this face (dil_test_screen.cpp).
#pragma once

#include "dil/render/dil_font.h"

#include <string>

namespace mob {

inline void load_font()
{
    static bool done = false;
    if (done)
        return;
    done = true;
    std::string dir = __FILE__;
    for (int up = 0; up < 3; ++up)   // tests/regress/mobile-1123 -> the root
        dir = dir.substr(0, dir.find_last_of("/\\"));
    dir += "/dil/fonts/roboto-flex/";
    dil::font::Face* reg = dil::font::load_file((dir + "RobotoFlex-Regular.ttf").c_str());
    dil::font::Face* med = dil::font::load_file((dir + "RobotoFlex-Medium.ttf").c_str());
    dil::font::Face* bold = dil::font::load_file((dir + "RobotoFlex-Bold.ttf").c_str());
    if (!reg)
        return;
    dil::font::register_face("sans-serif", dil::font::WeightNormal, false, reg);
    if (med)
        dil::font::register_face("sans-serif", 500, false, med);
    if (bold)
        dil::font::register_face("sans-serif", 700, false, bold);
    dil::font::set_default_family("sans-serif");
    dil::font::set_default(reg, 16.0f);
}

} // namespace mob
