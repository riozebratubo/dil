// State guide: the whole of the app's C++ entry point.
//
// The pantry (src/pantry.cpp) is the app's "business layer": it owns the
// items, publishes what the screens need into the Pantry global, and hands
// the list to the screens as a dil::Model. Starting it before run() means
// the first frame already has rows to show.

#include "dil/app/dil_app.h"

#include "main.dil.h"
#include "src/pantry.h"

int dil_main(dil::Application& app)
{
    app::pantry::start();
    return app.run<ui::StateGuide>();
}
