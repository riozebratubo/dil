// Several handlers of one event, a base's and its derived's (handlers_probe.dil):
// the order they run in, and what a `return` in one of them does to the rest.
#include "handlers_probe.dil.h"

#include "dil/runtime/dil_keycodes.h"
#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <string>

using dil::test::Screen;
using Probe = ui::HandlersProbe;

std::string& handlers_trail();

static std::string said()
{
    std::string t = handlers_trail();
    handlers_trail().clear();
    return t;
}

DIL_TEST(Handlers, each_runs_after_one_that_returned)
{
    Screen<Probe> s;
    s.frame();
    said();
    s.call_with([](Probe& p, const dil::Ctx& c) { p.fn_pick(c, 2, "x"); });
    COMPARE(said(), std::string("first2x second2x second-end third2x last2x "));
    s.call_with([](Probe& p, const dil::Ctx& c) { p.fn_pick(c, 1, "y"); });
    COMPARE(said(), std::string("first-left second1y third1y last1y "));
}

DIL_TEST(Handlers, keys_share_accepted)
{
    Screen<Probe> s;
    s.frame();
    said();
    s.key(dil::keys::Key_0);
    s.frame();
    COMPARE(said(), std::string("key-first key-first-end key-third "));
    s.key(dil::keys::Key_A);
    s.frame();
    COMPARE(said(), std::string("key-first key-third-taken "));
}

DIL_TEST(Handlers, the_first_to_take_back_is_the_answer)
{
    Screen<Probe> s;
    s.frame();
    const std::string want[] = { "back-first back-second back-last ", "back-first ", "back-first back-second ",
                                 "back-first back-second back-last " };
    for (int at = 0; at < 4; ++at)
    {
        s->set_stopAt(at);
        s.frame();
        said();
        COMPARE(s.back(), at != 0);
        // (Back is a key first: the handlers of Keys hear it, and leave it)
        COMPARE(said(), "key-first key-first-end key-third " + want[at]);
    }
}

DIL_TEST(Handlers, destruction_runs_the_derived_first)
{
    {
        Screen<Probe> s;
        s.frame();
        said();
    }
    COMPARE(said(), std::string("gone-last gone-second gone-first "));
}
