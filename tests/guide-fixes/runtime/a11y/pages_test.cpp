// Runtime item 5: hidden pages out of the accessibility tree.
//   .\tests\dil-test.ps1 -Suites tests\guide-fixes\runtime\a11y

#include "pages.dil.h"

#include "dil/runtime/dil_a11y.h"
#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <stdio.h>
#include <string>
#include <vector>

using dil::test::Screen;
namespace a11y = dil::a11y;

namespace {

bool has(const std::vector<a11y::Node>& nodes, const char* name)
{
    for (const a11y::Node& n : nodes)
        if (n.name == name)
            return true;
    return false;
}

void dump(const std::vector<a11y::Node>& nodes)
{
    for (const a11y::Node& n : nodes)
        printf("  %s:%s\n", a11y::role_name(n.role), n.name.c_str());
}

} // namespace

DIL_TEST(A11yPages, only_shown_pages)
{
    dil::test::ScreenOptions o;
    o.width  = 400;
    o.height = 600;
    Screen<ui::A11yPages> s(o);
    VERIFY(s.settle());
    std::vector<a11y::Node> nodes = a11y::tree(s.root());
    dump(nodes);
    VERIFY(has(nodes, "Stack one"));
    VERIFY(!has(nodes, "Stack two"));
    VERIFY(has(nodes, "Swipe one"));
    VERIFY(!has(nodes, "Swipe two"));

    s->set_page(1);
    s.frame();
    VERIFY(s.settle());
    nodes = a11y::tree(s.root());
    VERIFY(!has(nodes, "Stack one"));
    VERIFY(has(nodes, "Stack two"));
}
