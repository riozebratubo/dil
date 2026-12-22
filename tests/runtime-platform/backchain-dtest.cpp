// backchain-test.dil driven through
// dil::test::Screen<T> instead of backchain-test.cpp's hand-rolled frame()/
// call()/back() -- the same screen, the same checks, so a bug reintroduced
// here (see backchain-dtest.ps1 -Bug) fails exactly as it did on the old
// harness.
//
//   .\tests\runtime-platform\backchain-dtest.ps1
#include "backchain-test.dil.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

using dil::test::Screen;

namespace {

// Both orders Back's chain can be built in: the popup registers first, or the
// StackView does, depending on which the app happened to use first. Back must
// take them in the same order -- popup, then stack, then the screen -- either
// way, because the order things register in is process-wide and the second
// run in this same process inherits the first run's order.
void run(bool popup_first)
{
    Screen<ui::BackchainTest> s;

    if (popup_first)
    {
        s.call(&ui::BackchainTest::fn_openPopup);
        s.call(&ui::BackchainTest::fn_pushPage);
    }
    else
    {
        s.call(&ui::BackchainTest::fn_pushPage);
        s.call(&ui::BackchainTest::fn_openPopup);
    }
    const std::string how = popup_first ? " (popup used first)" : " (stack used first)";
    VERIFY2(s->popupUp() && s->depth() == 2 && s->page() == 1, "set up" + how);

    VERIFY2(s.back(), "Back 1 is taken" + how);
    VERIFY2(!s->popupUp() && s->depth() == 2 && s->page() == 1, "Back 1 closes the popup" + how);
    VERIFY2(s.back(), "Back 2 is taken" + how);
    VERIFY2(s->depth() == 1 && s->page() == 1, "Back 2 pops the stack" + how);
    VERIFY2(s.back(), "Back 3 is taken" + how);
    VERIFY2(s->depth() == 1 && s->page() == 0, "Back 3 reaches onBackPressed" + how);
    VERIFY2(!s.back(), "Back 4 goes to the app" + how);

    // An open drawer is closed by Back, sliding shut; shut, it is walked past.
    s.call(&ui::BackchainTest::fn_openDrawer);
    s.frames(30);
    VERIFY2(s->drawerAt() > 0.99f, "the drawer opened" + how);
    VERIFY2(s.back(), "Back with the drawer out is taken" + how);
    s.frames(30);
    VERIFY2(s->drawerAt() < 0.01f, "...and slides it shut" + how);
    VERIFY2(!s.back(), "with it shut again, Back goes to the app" + how);
}

} // namespace

// The popup first, then the stack: each in a Screen of its own, but both in
// the same process, since the chain's registration is process-wide and this
// is exactly the ordering risk the original suite's comment called out.
DIL_TEST(Backchain, popup_registered_first) { run(true); }
DIL_TEST(Backchain, stack_registered_first) { run(false); }

// A page a StackLayout is not showing keeps its `visible`, and did not count
// as hidden: being the innermost, it was asked first and took the key.
DIL_TEST(Backchain, a_page_not_shown_is_not_asked)
{
    Screen<ui::BackchainPages> s;
    VERIFY2(!s.back(), "with the page hidden, Back goes to the app");
    VERIFY2(s->takenByTwo() == 0, "and the hidden page heard nothing");
    s->set_shown(1);
    s.frame();
    VERIFY2(s.back(), "with the page shown, it takes Back");
    VERIFY2(s->takenByTwo() == 1, "once");
}
