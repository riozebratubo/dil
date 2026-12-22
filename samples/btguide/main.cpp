// Pulse: the whole of the app's C++ entry point. dil::bt needs nothing set
// up; the root's Component.onCompleted calls Ble.start(), which is
// pulse::bridge::start().

#include "dil/app/dil_app.h"

#include "pulse.dil.h"

int dil_main(dil::Application& app)
{
    return app.run<ui::Pulse>();
}
