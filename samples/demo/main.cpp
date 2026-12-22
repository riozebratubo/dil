// The demo's C++ entry point: an app with a native side, in fifteen lines.
//
// Once-only work goes before run(), where the platform is
// already live -- here that is the image provider `source: "image://swatch/..."`
// reaches. Per-frame work goes to run()'s callback, which is called at the top
// of every frame that is actually drawn; the demo counts those, and its screen
// binds to the count.
//
// Everything else the demo's C++ does -- the address book in contacts.cpp -- is
// reached from the screen's own `native` blocks and needs nothing here.

#include "dil/app/dil_app.h"

#include "app_state.h"
#include "demo.h"
#include "main_screen.dil.h"

int dil_main(dil::Application& app)
{

    demo::install_image_providers();

    return app.run<ui::MainScreen>([](dil::Application&) {
        // The host draws only when something changes, so this stands still
        // while the screen does -- and the screen reads it without waking
        // anything up.
        ++app::state.frames;
    });
}
