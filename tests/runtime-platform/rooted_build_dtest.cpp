// Component::build() is not virtual (2026-11-03: a virtual one kept every
// component's frame driver alive through its vtable, ~1.3 KB each, 120 KB of
// An app). A host that only knows a Component& -- the desktop preview,
// through the table `dilc --registry` writes, and every platform host, through
// Application::run<S>() -- reaches the generated build() through the pointer
// dil::rooted() sets. This drives rooted-build-test.dil's root that way only,
// and checks the frames really ran: a held component's bindings recomputed,
// its geometry read back by the root.
//
//   .\tests\runtime-platform\rooted-build-dtest.ps1
#include "rooted-build-test.dil.h"

#include "dil/runtime/dil_registry.h"
#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <memory>

namespace ui {
const dil::Registry& registry();   // rooted-registry.cpp, by dilc --registry
}
namespace uiglob {
const dil::Registry& registry();   // rooted-registry-globals.cpp: globals alone
}

namespace {

dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 300.0f;
    o.height = 200.0f;
    o.scale  = 1.0f;
    o.dt     = 0.016f;
    return o;
}

// One frame, the way a host draws one: through Component& and nothing else.
void frame(dil::test::detail::ScreenHost& host, dil::Component& comp)
{
    dil::run_frame_tasks();
    dil::Frame f = host.begin_frame();
    comp.build(f.ctx);
    dil::end(f);
}

void drive(dil::Component& comp)
{
    dil::test::detail::ScreenHost host(opts());
    auto& t = static_cast<ui::RootedTest&>(comp);

    frame(host, comp);
    frame(host, comp);
    EXPECT2(t.childN() == 0, "the held child's n reached the root");
    EXPECT2(t.childWidth() == 50.0, "the held child's width, laid out, reached the root");

    t.set_bumps(3);
    frame(host, comp);
    frame(host, comp);
    EXPECT2(t.childN() == 3, "a write recomputed the held child, and the root read it back");
    EXPECT2(t.childWidth() == 80.0, "the child's new width reached the root");
}

} // namespace

DIL_TEST(RootedBuild, registry_entry_is_rooted)
{
    const dil::ComponentInfo* info = ui::registry().find("RootedTest");
    EXPECT2(info != nullptr, "the registry lists RootedTest");
    if (!info)
        return;
    std::unique_ptr<dil::Component> comp(info->create());
    EXPECT2(comp->dil_build_fn_ != nullptr, "what the registry creates can be built through Component&");
    if (comp->dil_build_fn_)
        drive(*comp);
}

DIL_TEST(RootedBuild, rooted_new_component)
{
    // What Application::run<S>() does (dil_app.h's create_<S>).
    std::unique_ptr<dil::Component> comp(dil::rooted(new ui::RootedTest()));
    EXPECT2(comp->dil_build_fn_ != nullptr, "dil::rooted() sets the build pointer");
    drive(*comp);
}

DIL_TEST(RootedBuild, registry_of_globals_alone_is_empty)
{
    // It compiled at all: `kComponents[] = {}` did not (dilc review 2026-11-04h).
    EXPECT2(uiglob::registry().count == 0, "a UI with no component registers none");
    EXPECT2(uiglob::registry().find("RegistryPrefs") == nullptr, "a global is not a component");
}
