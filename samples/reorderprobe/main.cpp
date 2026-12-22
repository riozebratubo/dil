// The whole of a DIL app's C++.
//
// dil::Application is the host: the graphics surface, the render-on-demand loop,
// the lifecycle, input, configuration changes and the platform DIL reads as
// Screen.*. The platform's own entry point (android_main, wWinMain) brings it up
// and calls dil_main(); run() builds the screen and does not return until the
// app is closed.
//
// An app with C++ of its own has two places to put it: once-only work goes
// before run(), where the platform is already live, and
// per-frame work goes to run()'s callback --
//
//     app.run<ui::Reorderprobe>([](dil::Application& app) { ... });
//
// -- which samples/demo does. This app needs neither.

#include "dil/app/dil_app.h"

#include "reorderprobe.dil.h"

int dil_main(dil::Application& app)
{
    return app.run<ui::Reorderprobe>();
}
