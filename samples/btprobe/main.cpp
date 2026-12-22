// BT probe: the whole of the app's C++ entry point. dil::bt needs nothing set
// up; the screen's native functions (btprobe_app.h) do everything.

#include "dil/app/dil_app.h"

#include "btprobe.dil.h"
#include "btprobe_app.h"

namespace app {
State state;
}

int dil_main(dil::Application& app)
{
    return app.run<ui::BtProbe>();
}
