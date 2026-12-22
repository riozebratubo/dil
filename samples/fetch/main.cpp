// Fetch: the whole of the app's C++ entry point.
//
// dil::net needs nothing set up -- the first request makes the worker pool and
// installs the frame-task hook that delivers responses. The per-frame callback
// here is not the network's; it is the frame counter the screen shows, which is
// how the sample demonstrates that nothing is drawn while a request is in
// flight.

#include "dil/app/dil_app.h"
#include "dil/platform/dil_platform.h"

#include "fetch.dil.h"
#include "fetch_app.h"

namespace app {
State state;
}

int dil_main(dil::Application& app)
{
    // Where a download lands and an upload is read from: the app's own
    // storage, which is the one place it may always write.
    app::state.dir = dil::platform::files_dir();


    return app.run<ui::Fetch>([](dil::Application&) { ++app::state.frames; });
}
