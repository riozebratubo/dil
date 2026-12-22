// docs/ACCESSIBILITY.md, "Testing it": samples/a11yguide's steps driven
// headless through dil::test::Screen<T>, the accessibility tree read with
// dil::a11y::tree() exactly as every platform bridge reads it.
//
//   .\tests\guide-accessibility\a11yguide-test.ps1

#include "step1_bare.dil.h"
#include "step3_grouped.dil.h"
#include "step7_controls.dil.h"
#include "theme.dil.h"

#include "dil/runtime/dil_a11y.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <stdio.h>

#include <string>
#include <vector>

using dil::test::Screen;
namespace a11y = dil::a11y;

namespace {

// "Role:name" for every node, in reading order -- what a swipe would visit.
std::string reading(const std::vector<a11y::Node>& nodes)
{
    std::string s;
    for (const a11y::Node& n : nodes)
        s += (s.empty() ? "" : " | ") + std::string(a11y::role_name(n.role)) + ":" + n.name;
    return s;
}

const a11y::Node* find(const std::vector<a11y::Node>& nodes, const std::string& name)
{
    for (const a11y::Node& n : nodes)
        if (n.name == name)
            return &n;
    return nullptr;
}

} // namespace

// Step 1 is drawn by hand: a screen reader finds nothing at all.
DIL_TEST(A11yGuide, step1_has_no_tree)
{
    Screen<ui::Step1Bare> s({ .width = 400, .height = 800 });
    s.settle();
    COMPARE(a11y::tree(s.root()).size(), (size_t)0);
}

// Step 3: every control named, title and artist one node, the rows say where
// they are -- and every tap target is big enough to be clickable.
DIL_TEST(A11yGuide, step3_reads_in_order)
{
    Screen<ui::Step3Grouped> s({ .width = 400, .height = 800 });
    s.settle();
    const std::vector<a11y::Node> nodes = a11y::tree(s.root());
    printf("  %s\n", reading(nodes).c_str());
    COMPARE(nodes.front().name, std::string("Blue in Green, by Miles Davis"));
    VERIFY(find(nodes, "Play") != nullptr);
    VERIFY(find(nodes, "Volume") != nullptr);
    COMPARE(find(nodes, "Volume")->description, std::string("60%"));
    const a11y::Node* fav = find(nodes, "Favourite");
    VERIFY(fav && fav->checkable && !fav->checked);
    for (const a11y::Node& n : nodes)
        if (n.role == dil::AccessibleRole::Button)
            VERIFY2(n.clickable, n.name);
}

// The selectors find what a screen reader would: by role and by name.
DIL_TEST(A11yGuide, step3_tap_by_name)
{
    Screen<ui::Step3Grouped> s({ .width = 400, .height = 800 });
    s.settle();
    s.tap("name:'Play'");
    s.settle();
    VERIFY(s->playing());
    // The play button's name follows what a tap would do now.
    VERIFY(find(a11y::tree(s.root()), "Pause") != nullptr);

    s.tap("name:'Favourite'");
    s.settle();
    VERIFY(s->favourite());
    VERIFY(find(a11y::tree(s.root()), "Favourite")->checked);

    s.tap("name:'Louder'");
    s.settle();
    COMPARE(find(a11y::tree(s.root()), "Volume")->description, std::string("70%"));
}

// Step 7: the controls name themselves; the app named only the icon buttons
// and the slider. A modal Dialog hides the page while it is up.
DIL_TEST(A11yGuide, step7_controls_and_dialog)
{
    Screen<ui::Step7Controls> s({ .width = 400, .height = 900 });
    s.settle();
    const std::vector<a11y::Node> page = a11y::tree(s.root());
    printf("  %s\n", reading(page).c_str());
    VERIFY(find(page, "Previous track") != nullptr);
    VERIFY(find(page, "Play") != nullptr);
    const a11y::Node* vol = find(page, "Volume");
    VERIFY(vol && vol->role == dil::AccessibleRole::Slider);
    const a11y::Node* fav = find(page, "Favourite");
    VERIFY(fav && fav->role == dil::AccessibleRole::CheckBox && fav->checkable);
    VERIFY(find(page, "Sleep timer: off") != nullptr);
    VERIFY(find(page, "So What, by Miles Davis") != nullptr);

    s.tap("name:'Play'");
    s.settle();
    VERIFY(s->playing());

    s.call(&ui::Step7Controls::fn_openSleep);
    s.settle();
    const std::vector<a11y::Node> open = a11y::tree(s.root());
    printf("  %s\n", reading(open).c_str());
    VERIFY(find(open, "Play") == nullptr);          // the page is out of reach
    VERIFY(find(open, "30 minutes") != nullptr);
    VERIFY(find(open, "OK") != nullptr);
}

int main(int argc, char** argv) { return dil::test::run(argc, argv); }
