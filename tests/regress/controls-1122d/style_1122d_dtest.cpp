// Controls review 30 (2026-11-22) #2 (Fluent) and #3 (Cupertino):
//
//   .\tests\regress\dtest-run.ps1 -Dir controls-1122d -Dil style-1122d-probe.dil -Cpp style_1122d_dtest.cpp -Style fluent -TestArgs 'R30Fluent/*'
//   .\tests\regress\dtest-run.ps1 -Dir controls-1122d -Dil style-1122d-probe.dil -Cpp style_1122d_dtest.cpp -Style cupertino -TestArgs 'R30Cupertino/*'
#include "style-1122d-probe.dil.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <functional>
#include <stdio.h>
#include <vector>

using dil::test::Screen;
using P = ui::Style1122dProbe;
using S = Screen<P>;

namespace {

dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 400.0f;
    o.height = 200.0f;
    o.scale  = 1.0f;
    return o;
}

dil::Item* row(S& s, size_t i)
{
    const std::vector<dil::Item*>* k = s.root().child_list();
    return k && k->size() > i ? (*k)[i] : nullptr;
}

// The first visible Rectangle under `in` that `pick` takes, depth first.
dil::Item* find(dil::Item* in, const std::function<bool(const dil::Item&)>& pick)
{
    const std::vector<dil::Item*>* k = in ? in->child_list() : nullptr;
    if (!k)
        return nullptr;
    for (dil::Item* it : *k)
    {
        if (it->visible && dynamic_cast<dil::Rectangle*>(it) && pick(*it))
            return it;
        if (dil::Item* f = find(it, pick))
            return f;
    }
    return nullptr;
}

// x of what `pick` finds, from its row's left edge.
float at_of(S& s, size_t i, const std::function<bool(const dil::Item&)>& pick)
{
    dil::Item* r = row(s, i);
    dil::Item* f = find(r, pick);
    if (!r || !f)
        return -1000.0f;
    return f->frame.x - r->frame.x;
}

} // namespace

// The accent pill, 3 dp wide, at the start of the inset patch (4 dp in):
// x 4 left to right, 200 - 4 - 3 = 193 right to left.
DIL_TEST(R30Fluent, the_selected_pill_is_at_the_rows_start)
{
    S s(opts());
    s.frames(3);
    auto pill = [](const dil::Item& it) { return it.frame.w > 2.5f && it.frame.w < 3.5f; };
    const float ltr = at_of(s, 0, pill), rtl = at_of(s, 1, pill);
    printf("  pill x: ltr %.1f, rtl %.1f\n", ltr, rtl);
    COMPARE_NEAR(ltr, 4.0f, 0.01f);
    COMPARE_NEAR(rtl, 193.0f, 0.01f);
}

// The hairline, half a dp tall: 16 dp in from the leading edge. iOS draws it
// (Theme.rowSeparators; macOS' lists draw none), so the screen is iOS's.
DIL_TEST(R30Cupertino, the_separator_is_inset_from_the_leading_edge)
{
    // (Theme is a process static here, worked out at start-up: it reads the
    // platform again once the override is in.)
    struct Os
    {
        Os() { dil::platform::os_override() = "ios"; ui::Theme::set_rowSeparators(ui::Theme::fn_platformRowSeparators()); }
        ~Os() { dil::platform::os_override() = nullptr; ui::Theme::set_rowSeparators(ui::Theme::fn_platformRowSeparators()); }
    } os;
    S s(opts());
    s.frames(3);
    auto line = [](const dil::Item& it) { return it.frame.h > 0.25f && it.frame.h < 0.75f; };
    const float ltr = at_of(s, 0, line), rtl = at_of(s, 1, line);
    printf("  hairline x: ltr %.1f, rtl %.1f\n", ltr, rtl);
    COMPARE_NEAR(ltr, 16.0f, 0.01f);
    COMPARE_NEAR(rtl, 0.0f, 0.01f);
}
