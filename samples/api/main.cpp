// Api: the whole of the app's C++ entry point.
//
// Nothing to set up. api.req was compiled into classes at build time, the
// screen's Request elements hold them, and the first send() makes dil::net's
// worker pool and installs the frame-task hook that delivers the answers.

#include "dil/app/dil_app.h"

#include "api.dil.h"

int dil_main(dil::Application& app)
{
    return app.run<ui::Api>();
}
