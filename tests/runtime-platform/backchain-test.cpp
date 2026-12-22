// Drives tests\runtime-platform\backchain-test.dil: Back walks popup -> StackView ->
// the screen's onBackPressed -> the app, in that order whatever order the
// pieces were first used in.
//
//   tests\runtime-platform\controls-test.ps1 -Name backchain-test
#include "backchain-test.dil.h"

#include "dil/runtime/dil_keycodes.h"

#include <stdio.h>

#include <string>

namespace {

int failures = 0;
int checks   = 0;

void check(bool ok, const std::string& what)
{
    ++checks;
    if (!ok)
    {
        ++failures;
        printf("FAIL %s\n", what.c_str());
    }
}

double g_now = 0.0;

void frame(ui::BackchainTest& s)
{
    g_now += 0.016;
    dil::set_frame_time(0.016f, g_now);
    dil::Frame f = dil::begin_region(dil::Rect{ 0.0f, 0.0f, 400.0f, 800.0f }, 1.0f);
    s.build(f.ctx);
    dil::end(f);
}

bool back(ui::BackchainTest& s)
{
    dil::input::key(true, dil::keys::Key_Back, 0, nullptr, false, g_now);
    dil::input::key(false, dil::keys::Key_Back, 0, nullptr, false, g_now);
    frame(s);
    bool press = false, release = false;
    for (const dil::input::KeyResult& r : dil::input::key_results())
        if (r.key == dil::keys::Key_Back)
            (r.press ? press : release) = r.accepted;
    check(press == release, "Back's release goes the way its press did");
    for (int i = 0; i < 5; ++i)
        frame(s);
    return press;
}

void call(ui::BackchainTest& s, void (ui::BackchainTest::*fn)(const dil::Ctx&))
{
    dil::Frame f = dil::begin_region(dil::Rect{ 0.0f, 0.0f, 400.0f, 800.0f }, 1.0f);
    s.build(f.ctx);
    (s.*fn)(f.ctx);
    dil::end(f);
    for (int i = 0; i < 5; ++i)
        frame(s);
}

void run(bool popup_first)
{
    ui::BackchainTest s;
    frame(s);
    // The order each piece first registers with the chain differs between the
    // two runs; the order Back takes them in must not.
    if (popup_first)
    {
        call(s, &ui::BackchainTest::fn_openPopup);
        call(s, &ui::BackchainTest::fn_pushPage);
    }
    else
    {
        call(s, &ui::BackchainTest::fn_pushPage);
        call(s, &ui::BackchainTest::fn_openPopup);
    }
    const std::string how = popup_first ? " (popup used first)" : " (stack used first)";
    check(s.popupUp() && s.depth() == 2 && s.page() == 1, "set up" + how);

    check(back(s), "Back 1 is taken" + how);
    check(!s.popupUp() && s.depth() == 2 && s.page() == 1, "Back 1 closes the popup" + how);
    check(back(s), "Back 2 is taken" + how);
    check(s.depth() == 1 && s.page() == 1, "Back 2 pops the stack" + how);
    check(back(s), "Back 3 is taken" + how);
    check(s.depth() == 1 && s.page() == 0, "Back 3 reaches onBackPressed" + how);
    check(!back(s), "Back 4 goes to the app" + how);

    // An open drawer is closed by Back, sliding shut; shut, it is walked past.
    call(s, &ui::BackchainTest::fn_openDrawer);
    for (int i = 0; i < 30; ++i)
        frame(s);
    check(s.drawerAt() > 0.99f, "the drawer opened" + how);
    check(back(s), "Back with the drawer out is taken" + how);
    for (int i = 0; i < 30; ++i)
        frame(s);
    check(s.drawerAt() < 0.01f, "...and slides it shut" + how);
    check(!back(s), "with it shut again, Back goes to the app" + how);
}

} // namespace

int main()
{
    // The popup first, in a fresh process: the order that registered the
    // popup machinery before the StackView on the device, where Back then
    // popped the stack under the open popup. Registration is process-wide,
    // so the second run inherits the first run's order.
    run(true);
    run(false);
    printf("%d of %d checks passed\n", checks - failures, checks);
    return failures ? 1 : 0;
}
