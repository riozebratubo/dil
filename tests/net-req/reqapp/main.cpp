// reqapp: the whole of the app's C++ entry point.
//
// Nothing to set up. The .req was compiled into req::GetAnything at build
// time, and the first send() makes dil::net's worker pool and installs the
// frame-task hook that delivers what comes back.

#include "dil/app/dil_app.h"

#include "api.req.h"
#include "reqapp.dil.h"

int dil_main(dil::Application& app)
{
    return app.run<ui::Reqapp>();
}
