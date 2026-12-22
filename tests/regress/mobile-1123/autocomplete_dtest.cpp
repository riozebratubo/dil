// AutocompleteField.
//
//   .\tests\regress\dtest-run.ps1 -Dir mobile-1123 -Dil autocomplete-probe.dil -Cpp autocomplete_dtest.cpp [-Style x]
#include "autocomplete-probe.dil.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"
#include "mobile_font.h"
#include "dil/runtime/dil_keycodes.h"

#include <stdlib.h>
#include <string>

using dil::test::Screen;
using P = ui::AutocompleteProbe;
using S = Screen<P>;

namespace {
dil::test::ScreenOptions opts()
{
    mob::load_font();
    dil::test::ScreenOptions o;
    o.width  = 400.0f;
    o.height = 500.0f;
    o.scale  = 1.0f;
    return o;
}
std::string shot_path(const char* what)
{
    const char* st = getenv("MOB_SHOT_STYLE");
    std::string dir = __FILE__;
    size_t cut = dir.find_last_of("/\\");
    dir = cut == std::string::npos ? std::string(".") : dir.substr(0, cut);
    return dir + "/shots/" + (st ? st : "style") + "-" + what + ".png";
}
void focus_ac(S& s)
{
    s.call_with([&](P& p, const dil::Ctx& c) { p.fn_focusAc(c); });
    s.frames(2);
}
} // namespace

DIL_TEST(MobAutocomplete, typing_filters_and_opens)
{
    S s(opts());
    s.frames(2);
    focus_ac(s);
    s.type("co");
    s.frames(3);
    // Colombia and Costa Rica ("contains").
    VERIFY(s->acOpen());
    COMPARE(s->acCount(), 2);
    s.type("s");
    s.frames(3);
    COMPARE(s->acCount(), 1);
}

DIL_TEST(MobAutocomplete, prefix_mode)
{
    S s(opts());
    s.frames(2);
    s.call_with([&](P& p, const dil::Ctx& c) { p.fn_focusPre(c); });
    s.frames(2);
    s.type("c");
    s.frames(3);
    // Chile, Colombia, Costa Rica, Cuba -- not Ecuador.
    COMPARE(s->preCount(), 4);
}

DIL_TEST(MobAutocomplete, arrows_and_return_pick)
{
    S s(opts());
    s.frames(2);
    focus_ac(s);
    s.type("co");
    s.frames(3);
    s.key(dil::keys::Key_Down);
    s.frames(2);
    COMPARE(s->acLit(), 0);
    s.key(dil::keys::Key_Down);
    s.frames(2);
    COMPARE(s->acLit(), 1);
    s.key(dil::keys::Key_Return);
    s.frames(3);
    VERIFY(!s->acOpen());
    COMPARE(std::string(s->acText().c_str()), std::string("Costa Rica"));
    COMPARE(s->lastActivated(), 4);   // its index in the model
    COMPARE(s->accepts(), 0);
    // Return again, nothing lit: accepted.
    s.key(dil::keys::Key_Return);
    s.frames(2);
    COMPARE(s->accepts(), 1);
}

DIL_TEST(MobAutocomplete, escape_closes_and_tap_picks)
{
    S s(opts());
    s.frames(2);
    focus_ac(s);
    s.type("br");
    s.frames(3);
    VERIFY(s->acOpen());
    s.key(dil::keys::Key_Escape);
    s.frames(2);
    VERIFY(!s->acOpen());
    s.type("a");
    s.frames(3);
    VERIFY(s->acOpen());
    (void)s.grab().matches(shot_path("autocomplete"));
    // The first row sits under the field.
    s.tap(100.0f, (float)s->acBottom() + 4.0f + 8.0f + 20.0f);
    s.frames(3);
    VERIFY(!s->acOpen());
    COMPARE(std::string(s->acText().c_str()), std::string("Brazil"));
    COMPARE(s->lastActivated(), 1);
}
