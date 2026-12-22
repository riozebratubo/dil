// Demo App: main() of the converted app, written by qt2dil from main.cpp.
// What DIL does itself is not carried over: the application object and its names, the
// window and its icon, high-DPI rounding, the engine, loading the root component, the
// fonts (FONTS in CMakeLists.txt) and the event loop.

#include "dil/app/dil_app.h"
#include "dil/platform/dil_platform.h"

#include "main.dil.h"

int dil_main(dil::Application& app)
{
    return app.run<ui::Main>();
}
