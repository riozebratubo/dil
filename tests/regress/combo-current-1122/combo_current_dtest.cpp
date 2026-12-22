// A ComboBox's open list still says which row is current while the highlight
// is on another (combo-current-probe.dil). Grabs the open list with the
// highlight two rows below the current one, and on the current one, as
// shots/<style>-*.actual.png for a look. Run in every style:
//
//   .\tests\regress\combo-current-1122\combo-current-dtest.ps1
#include "combo-current-probe.dil.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <stdlib.h>
#include <string>

using dil::test::Screen;
using P = ui::ComboCurrentProbe;

namespace {

dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 320.0f;
    o.height = 360.0f;
    o.scale  = 1.0f;
    return o;
}

template <class F>
void run(Screen<P>& s, F fn)
{
    s.call_with([&](P& p, const dil::Ctx& c) { (p.*fn)(c); });
    s.frames(30);
}

std::string shot(const char* what)
{
    const char* st = getenv("COMBO_SHOT_STYLE");
    std::string dir = __FILE__;
    size_t cut = dir.find_last_of("/\\");
    dir = cut == std::string::npos ? std::string(".") : dir.substr(0, cut);
    return dir + "/shots/" + (st ? st : "style") + "-" + what + ".png";
}

} // namespace

DIL_TEST(ComboCurrent1122, current_row_marked_while_another_is_lit)
{
    Screen<P> s(opts());
    s.frames(4);
    run(s, &P::fn_openIt);
    DIL_EXPECT_COMPARE(s->isOpen(), true);
    DIL_EXPECT_COMPARE(s->lit(), 1);
    s.grab().matches(shot("lit-current"));
    run(s, &P::fn_litTwoDown);
    DIL_EXPECT_COMPARE(s->lit(), 3);
    s.grab().matches(shot("lit-other"));
}

// Rows given by `delegate:` move the highlight under the pointer as the box's
// own do (2026-12-22: only the default row did, so hovering lit nothing).
DIL_TEST(ComboCurrent1122, pointer_moves_the_highlight_over_own_rows)
{
    Screen<P> s(opts());
    s.frames(4);
    run(s, &P::fn_openOwn);
    DIL_EXPECT_COMPARE(s->ownOpen(), true);
    DIL_EXPECT_COMPARE(s->ownLit(), 1);
    int moved = 0;
    for (float y = 4.0f; y < 360.0f; y += 8.0f)
    {
        const int before = s->over();
        s.hover(100.0f, y);
        s.frames(2);
        if (s->over() == before)
            continue;
        ++moved;
        DIL_EXPECT_COMPARE(s->ownLit(), s->over());
    }
    DIL_EXPECT_COMPARE(moved >= 3, true);
}
