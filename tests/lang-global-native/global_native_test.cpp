// `global X native "app::jobs"`: its body-less functions are direct calls of
// the app's C++ functions -- by the .dil's name in a namespace or a class,
// through a pattern ({snake}, {name} after an object), or one function named
// outright -- and a handler's `when (...)` runs it only when the test holds.
#include "native_probe.dil.h"

#include "jobs.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <string>

using dil::test::Screen;

namespace app {
namespace jobs {

void        cancel(int id) { g_log.push_back("cancel " + std::to_string(id)); }
void        unpin(const ui::Ref& pin) { g_log.push_back("unpin " + pin.screen + "#" + std::to_string(pin.at)); }
bool        isPinned(const std::string& key) { return key == "a"; }
std::string label(int at) { return "rev " + std::to_string(ui::Jobs::revision()) + " at " + std::to_string(at); }
int         resume_cut(int id) { return id * 10; }

} // namespace jobs

namespace names {
std::string next_name() { return "New folder (2)"; }
int         copy_all(int a, int b) { return a + b; }
}

Store& store()
{
    static Store s;
    return s;
}

} // namespace app

DIL_TEST(GlobalNative, a_bodyless_function_calls_the_namespaces_function)
{
    app::jobs::g_log.clear();
    Screen<ui::NativeProbe> s;
    s.frame();
    VERIFY(s->pinned());

    s.call_with([](ui::NativeProbe& p, const dil::Ctx& c) { p.fn_cancelIt(c); });
    s.call_with([](ui::NativeProbe& p, const dil::Ctx& c) { p.fn_unpinIt(c); });
    COMPARE(app::jobs::g_log.size(), size_t(2));
    COMPARE(app::jobs::g_log[0], std::string("cancel 7"));
    COMPARE(app::jobs::g_log[1], std::string("unpin DISPLAY1#2"));
}

DIL_TEST(GlobalNative, a_binding_follows_its_reads)
{
    ui::Jobs::set_revision(0);
    Screen<ui::NativeProbe> s;
    s.frame();
    COMPARE(s->label(), std::string("rev 0 at 3"));
    ui::Jobs::set_revision(4);
    s.frame();
    COMPARE(s->label(), std::string("rev 4 at 3"));
    ui::Jobs::set_revision(0);
}

DIL_TEST(GlobalNative, a_function_names_its_own_and_a_native_body_stays)
{
    Screen<ui::NativeProbe> s;
    s.frame();
    int resumed = 0, twice = 0, direct = 0;
    s.call_with([&](ui::NativeProbe& p, const dil::Ctx& c) { resumed = p.fn_resumeIt(c); });
    s.call_with([&](ui::NativeProbe& p, const dil::Ctx& c) { twice = p.fn_twiceOf(c, 21); });
    s.call_with([&](ui::NativeProbe& p, const dil::Ctx& c) { direct = p.fn_direct(c, 20, 3); });
    COMPARE(resumed, 50);
    COMPARE(twice, 42);
    COMPARE(direct, 23);
}

DIL_TEST(GlobalNative, patterns_snake_object_and_class)
{
    app::store().total = 0;
    Screen<ui::NativeProbe> s;
    s.frame();
    COMPARE(s->four(), 4);
    COMPARE(s->copied(), 7);
    std::string name;
    int         sum = 0;
    s.call_with([&](ui::NativeProbe& p, const dil::Ctx& c) { name = p.fn_nameIt(c); });
    s.call_with([&](ui::NativeProbe& p, const dil::Ctx& c) { p.fn_addIt(c, 5); });
    s.call_with([&](ui::NativeProbe& p, const dil::Ctx& c) { sum = p.fn_addIt(c, 6); });
    COMPARE(name, std::string("New folder (2)"));
    COMPARE(sum, 11);
}

DIL_TEST(HandlerWhen, a_signals_handler_takes_only_its_own)
{
    Screen<ui::NativeProbe> s;
    s.frame();
    ui::Jobs::asked(1, "one ");
    ui::Jobs::asked(2, "two ");
    ui::Jobs::asked(3, "three ");
    ui::Jobs::asked(2, "again");
    s.frame();
    COMPARE(s->heard(), std::string("two again"));
    COMPARE(s->heardAll(), std::string("one two three again"));

    // The test is made as each event comes: with another pane, others'.
    s->set_pane(3);
    s.frame();
    ui::Jobs::asked(3, "!");
    ui::Jobs::asked(2, "?");
    s.frame();
    COMPARE(s->heard(), std::string("two again!"));
}

DIL_TEST(HandlerWhen, a_change_handler_takes_one_too)
{
    Screen<ui::NativeProbe> s;
    s.frame();
    s->set_count(5);
    s.frame();
    COMPARE(s->big(), 0);
    s->set_count(11);
    s.frame();
    COMPARE(s->big(), 1);
    s->set_count(3);
    s.frame();
    COMPARE(s->big(), 1);
}

DIL_TEST(GlobalNativeState, read_properties_follow_refresh)
{
    app::engine::g = app::engine::State();
    ui::Engine::attach();
    ui::Engine::refresh();
    Screen<ui::NativeProbe> s;
    s.frame();
    COMPARE(s->engine(), std::string("false 0 [] 3 3 0"));

    app::engine::g.running    = true;
    app::engine::g.total      = 42;
    app::engine::g.last_error = "disk full";
    s.frame();
    COMPARE(s->engine(), std::string("false 0 [] 3 3 0"));   // not until refresh()
    const uint32_t volume_was = ui::Engine::volume_version();
    ui::Engine::refresh();
    s.frame();
    COMPARE(s->engine(), std::string("true 42 [disk full] 3 3 42"));
    COMPARE(ui::Engine::volume_version(), volume_was);     // what did not change did not move
}

DIL_TEST(GlobalNativeState, a_write_goes_to_the_setter_and_keeps_its_answer)
{
    app::engine::g = app::engine::State();
    ui::Engine::attach();
    ui::Engine::refresh();
    Screen<ui::NativeProbe> s;
    s.frame();
    s.call_with([](ui::NativeProbe& p, const dil::Ctx& c) { p.fn_turnTo(c, 7); });
    COMPARE(app::engine::g.volume, 7);
    COMPARE(ui::Engine::volume(), 7);
    s.call_with([](ui::NativeProbe& p, const dil::Ctx& c) { p.fn_turnTo(c, 50); });
    COMPARE(app::engine::g.volume, 10);
    COMPARE(ui::Engine::volume(), 10);                     // the app clamped it
    ui::Engine::set_volume(-4);                            // C++ through the global: the same
    COMPARE(ui::Engine::volume(), 0);
}

DIL_TEST(GlobalNativeState, a_native_signal_is_the_apps_own)
{
    ui::Engine::attach();
    ui::Engine::attach();                                  // once, however often
    Screen<ui::NativeProbe> s;
    s.frame();
    app::engine::finished(true, 7);
    app::engine::finished(false, 2);
    app::engine::changed();
    s.frame();
    COMPARE(s->done(), std::string("ok 7;failed 2;"));
    COMPARE(s->moves(), 1);
}
