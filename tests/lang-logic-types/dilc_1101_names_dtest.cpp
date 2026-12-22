// The dilc review of 2026-11-01 (dilc-1101-names-probe.dil): a screen reader
// starting reaches the Accessible.name of a component held by one that names
// nothing itself, and of one in a block's copies (Component::names_below).
//
//   .\tests\lang-logic-types\dilc-1101-names-dtest.ps1
#include "dilc-1101-names-probe.dil.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <string>

using dil::test::Screen;

namespace {

dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 100.0f;
    o.height = 100.0f;
    o.scale  = 1.0f;
    return o;
}

// Every name under `it`, depth first.
void names(const dil::Item* it, std::string& out)
{
    if (it->accessible)
        out += it->accessible->name + ";";
    if (it->child_list())
        for (const dil::Item* k : *it->child_list())
            names(k, out);
}

// No screen reader while the screen settles, then one starts.
template <class T>
void before_after(std::string& before, std::string& after)
{
    dil::a11y::set_names_wanted(false);
    Screen<T> s(opts());
    s.frames(5);
    names(&s.root(), before);
    dil::a11y::set_names_wanted(true);   // as it was for the next test
    s.frames(3);
    names(&s.root(), after);
}

} // namespace

DIL_TEST(Dilc1101Names, root_component)
{
    std::string before, after;
    before_after<ui::D1101NamedTile>(before, after);
    DIL_EXPECT_COMPARE(before, std::string(";"));
    DIL_EXPECT_COMPARE(after, std::string("tile a;"));
}

DIL_TEST(Dilc1101Names, held_by_one_naming_nothing)
{
    std::string before, after;
    before_after<ui::D1101NamesHolder>(before, after);
    DIL_EXPECT_COMPARE(before, std::string(";"));
    DIL_EXPECT_COMPARE(after, std::string("tile b;"));   // stayed "" before
}

DIL_TEST(Dilc1101Names, in_copies)
{
    std::string before, after;
    before_after<ui::D1101NamesInCopies>(before, after);
    DIL_EXPECT_COMPARE(before, std::string(";;;"));
    DIL_EXPECT_COMPARE(after, std::string("tile r0;tile r1;tile r2;"));
}
