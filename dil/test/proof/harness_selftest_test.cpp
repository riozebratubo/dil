// dil::test::Screen<T> and its selector
// engine, against harness-selftest.dil, which every other T2 proof suite
// (ported onto typed accessors) never exercises.
//
//   .\dil\test\proof\harness-selftest.ps1
#include "harness-selftest.dil.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

using dil::test::Screen;

DIL_TEST(HarnessSelftest, id_role_name_text_selectors)
{
    Screen<ui::HarnessSelftest> s;
    s.settle();

    dil::test::Found by_id = s.find("#incButton");
    VERIFY(by_id.valid());
    VERIFY(by_id.enabled());
    COMPARE_GT(by_id.rect().w, 0.0f);

    dil::test::Found by_role = s.find("role:Button");
    VERIFY(by_role.valid());
    COMPARE(by_role.item(), by_id.item());

    dil::test::Found by_name = s.find("name:'Tap me'");
    VERIFY(by_name.valid());
    COMPARE(by_name.item(), by_id.item());

    dil::test::Found by_text = s.find("text:'taps: 0'");
    VERIFY(by_text.valid());
    COMPARE(by_text.text(), std::string("taps: 0"));

    dil::test::Found nothing = s.find("name:'no such control'");
    VERIFY(!nothing.valid());

    std::vector<dil::test::Found> all_buttons = s.find_all("role:Button");
    COMPARE(all_buttons.size(), (size_t)1);
}

DIL_TEST(HarnessSelftest, tap_by_selector_and_by_found)
{
    Screen<ui::HarnessSelftest> s;
    s.settle();

    s.tap("#incButton");
    COMPARE(s->taps(), 1);
    COMPARE(s.find("#label").text(), std::string("taps: 1"));

    dil::test::Found btn = s.find("#incButton");
    s.tap(btn);
    COMPARE(s->taps(), 2);
}

DIL_TEST(HarnessSelftest, advance_moves_the_virtual_clock)
{
    Screen<ui::HarnessSelftest> s;
    const double before = s.now();
    s.advance(100);
    COMPARE_GE(s.now() - before, 0.1 - 1e-6);
}

// A property written from C++ between frames asks for no frame of its own:
// settle() must still run one, or every binding reading it stays stale
// (tools/docs-guides/testing/settle_probe.cpp, fixed 2026-10-19).
DIL_TEST(HarnessSelftest, settle_after_a_cpp_write_recomputes)
{
    Screen<ui::HarnessSelftest> s;
    s.settle();
    s->set_taps(5);
    VERIFY(s.settle());
    COMPARE(s.find("#label").text(), std::string("taps: 5"));
}

DIL_TEST(HarnessSelftest, back_with_no_handler_reaches_the_app)
{
    Screen<ui::HarnessSelftest> s;
    s.settle();
    VERIFY(!s.back());
}
