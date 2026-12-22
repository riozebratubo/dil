// A proof, the C++ side: Screen<T>'s spies and the selector
// engine's types, predicates, combinators and id paths.
#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include "counter.dil.h"

DIL_TEST(G1Screen, spy_on_own_and_inner_signal)
{
    dil::test::Screen<ui::Counter> s;
    s.settle();
    auto bumped  = s.spy("bumped");
    auto clicked = s.spy("#inc", "clicked");
    VERIFY(bumped->valid());
    VERIFY(clicked->valid());
    s.tap("#inc");
    COMPARE(bumped->count(), 1);
    COMPARE(clicked->count(), 1);
    COMPARE(bumped->value(0, 0).as_int(), 1);
    COMPARE(bumped->value(0, 1).as_string(), std::string("inc"));
    COMPARE(s->count(), 1);
    VERIFY(!s.wait(*bumped, 30));
}

DIL_TEST(G1Screen, two_spies_on_one_signal)
{
    dil::test::Screen<ui::Counter> s;
    s.settle();
    auto a = s.spy("bumped");
    {
        auto b = s.spy("bumped");
        s.tap("#inc");
        COMPARE(a->count(), 1);
        COMPARE(b->count(), 1);
    }
    s.tap("#inc");   // b went: a still hears it
    COMPARE(a->count(), 2);
}

DIL_TEST(G1Screen, selectors)
{
    dil::test::Screen<ui::Counter> s;
    s.settle();
    COMPARE((int)s.find_all("Label").size(), 3);
    COMPARE(s.find("Column > Label:nth(1)").text(), std::string("second"));
    COMPARE(s.find("Label{text='third'}").text(), std::string("third"));
    // Type or derived: the TallButton is a Button as well.
    COMPARE((int)s.find_all("Button").size(), 2);
    COMPARE((int)s.find_all("TallButton").size(), 1);
    VERIFY(s.find("Button{text='Tall'}").item() == s.find("TallButton").item());
    VERIFY(s.find("#tall").item() == s.find("TallButton").item());
    COMPARE(s.find("TallButton").prop("text"), std::string("Tall"));
    COMPARE((int)s.find_all("Counter Button").size(), 2);
    COMPARE((int)s.find_all("Label:nth(7)").size(), 0);
    std::string why;
    VERIFY(!dil::test::selector_ok("Button{text=", &why));
    VERIFY(!why.empty());
}
