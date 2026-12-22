// dil::color::theme_role (dil/color/dil_dynamic_color.cpp): what the Material
// You Theme reads every role through. It keeps the schemes it made, and two
// Themes with other inputs read in turn -- a light page and a dark sheet, two
// seeds -- must each get their own scheme's colours without making a whole
// scheme again for every role they read.
//
//   .\tests\runtime-platform\theme-role-test.ps1

#include "dil/color/dil_dynamic_color.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <string>

// dil_screen.cpp's globals_epoch() asks the catalogue's version; no
// translations here.
namespace dil {
namespace i18n {
unsigned version() { return 0; }
} // namespace i18n
} // namespace dil

namespace {

int checks = 0, failures = 0;

void check(bool ok, const std::string& what)
{
    ++checks;
    if (!ok)
    {
        ++failures;
        std::printf("FAIL %s\n", what.c_str());
    }
}

using namespace dil::color;

struct Inputs
{
    uint32_t seed;   // dil::Color's packing, as the Theme hands it over
    int      variant;
    double   contrast;
    bool     dark;
    int      spec;
};

// What make_scheme says the role is, in dil::Color's packing.
uint32_t expected(const Inputs& in, int role)
{
    const Scheme s = make_scheme(from_dil(in.seed), (Variant)in.variant, in.dark, in.contrast,
                                 in.spec >= 2025 ? Spec::Spec2025 : Spec::Spec2021);
    return to_dil(s.argb[role]);
}

double ms_since(std::chrono::steady_clock::time_point t)
{
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count();
}

} // namespace

int main()
{
    const Inputs themes[] = {
        { to_dil(0xFF6750A4u), 0, 0.0, false, 2021 },
        { to_dil(0xFF6750A4u), 0, 0.0, true, 2021 },
        { to_dil(0xFF0078D4u), 2, 0.5, false, 2025 },
    };
    const int n = (int)(sizeof themes / sizeof themes[0]);

    // Read in turn, role by role: each its own scheme's colour.
    bool all_right = true;
    for (int role = 0; role < kRoleCount; ++role)
        for (int t = 0; t < n; ++t)
        {
            const Inputs& in = themes[t];
            if (theme_role(role, in.seed, in.variant, in.contrast, in.dark, in.spec, false) != expected(in, role))
                all_right = false;
        }
    check(all_right, "every role of three themes read in turn is its own scheme's");

    // Kept: reading the three in turn costs about what reading one does.
    auto one = std::chrono::steady_clock::now();
    for (int round = 0; round < 50; ++round)
        for (int role = 0; role < kRoleCount; ++role)
            theme_role(role, themes[0].seed, themes[0].variant, themes[0].contrast, themes[0].dark, themes[0].spec,
                       false);
    const double single = ms_since(one);
    auto turn = std::chrono::steady_clock::now();
    for (int round = 0; round < 50; ++round)
        for (int role = 0; role < kRoleCount; ++role)
            for (int t = 0; t < n; ++t)
                theme_role(role, themes[t].seed, themes[t].variant, themes[t].contrast, themes[t].dark,
                           themes[t].spec, false);
    const double alternating = ms_since(turn);
    // Making the scheme again for every read was ~100 times one theme's cost.
    check(alternating < single * 3 * 10 + 20,
          "three themes in turn are not made again per role (" + std::to_string(alternating) + " ms vs " +
              std::to_string(single) + " ms for one)");

    // A NaN contrast is one key (read as 0), not a miss every time.
    const uint32_t a = theme_role(0, themes[0].seed, 0, std::nan(""), false, 2021, false);
    check(a == expected(themes[0], 0), "a NaN contrast reads as standard");

    std::printf("%d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
