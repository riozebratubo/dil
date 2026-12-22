// samples/calculatortheme's own screen, driven headless at a phone's scale:
// keys by their accessible names, the history Drawer's rows swiped and
// tapped. Written while building the sample (2026-10-06), when a swipe in the
// drawer looked dead in the preview -- it was the preview script pressing
// while the drawer still slid in; these hold the real behaviour.
//
//   .\tests\apps-calculatortheme\drawer-swipe-dtest.ps1 -App [-Style fluent]
//
// `persist` is in memory here (no settings file is opened), and shared by the
// tests in this process, so each check reads only what its own steps did.
#include "calculatortheme.dil.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <math.h>

#include <string>

using dil::test::Screen;
using App = Screen<ui::CalculatorTheme>;

namespace {

const float kScale = 2.8125f;

dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 400.0f;
    o.height = 890.0f;
    o.scale  = kScale;
    return o;
}

// find() answers in device px; taps and swipes take dp.
float cx(const dil::Rect& r) { return (r.x + r.w * 0.5f) / kScale; }
float cy(const dil::Rect& r) { return (r.y + r.h * 0.5f) / kScale; }
float bottom(const dil::Rect& r) { return (r.y + r.h) / kScale; }

void keys(App& s, std::initializer_list<const char*> names)
{
    for (const char* n : names)
    {
        s.tap(std::string("name:'") + n + "'");
        s.settle();
    }
}

void open_history(App& s)
{
    s.tap("name:'History'");
    EXPECT2(s.settle(), "the drawer settles");
}

// The first history row's centre, in dp: under the drawer's title row (where
// Clear is), as find() cannot name one copy of a delegate.
float first_row_y(App& s) { return bottom(s.find("#clearHistory").rect()) + 28.0f; }

} // namespace

DIL_TEST(CalculatorTheme, keys_evaluate_and_remember)
{
    App s(opts());
    EXPECT2(s.settle(), "the screen settles");
    keys(s, { "AC", "6", "×", "7", "=" });
    EXPECT_COMPARE(s->ans(), std::string("42"));
    EXPECT2(s->justEvaluated(), "= evaluated");
    EXPECT2(s->historyBlob().rfind("6 * 7|42", 0) == 0 || s->historyBlob().find("|42") != std::string::npos,
            "the history leads with 6×7 (" + s->historyBlob() + ")");
}

DIL_TEST(CalculatorTheme, a_row_swiped_aside_is_deleted)
{
    App s(opts());
    EXPECT2(s.settle(), "the screen settles");
    keys(s, { "AC", "8", "+", "1", "=" });
    const std::string before = s->historyBlob();
    EXPECT2(before.find("|9") != std::string::npos, "8+1 was remembered (" + before + ")");

    open_history(s);
    const float y = first_row_y(s);
    s.swipe_at(250.0f, y, -200.0f, 0.0f, 400);   // all the way aside: deleted
    EXPECT2(s.settle(), "the swipe settles");

    const std::string after = s->historyBlob();
    EXPECT2(after.size() < before.size() && after.find("|9") == std::string::npos,
            "the 8+1 row is gone (" + before + " -> " + after + ")");
}

DIL_TEST(CalculatorTheme, a_row_tapped_comes_back_to_the_line)
{
    App s(opts());
    EXPECT2(s.settle(), "the screen settles");
    keys(s, { "AC", "9", "×", "9", "=" });
    keys(s, { "AC" });
    EXPECT_COMPARE(s->lineText(), std::string(""));

    open_history(s);
    s.tap(150.0f, first_row_y(s));
    EXPECT2(s.settle(), "the restore settles");
    EXPECT_COMPARE(s->lineText(), std::string("9×9"));
    EXPECT2(!s->justEvaluated(), "the expression is open to edit");
    EXPECT_COMPARE(s->preview(), std::string("81"));
}
