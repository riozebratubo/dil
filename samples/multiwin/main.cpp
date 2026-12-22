// The whole of a DIL app's C++: see samples/blank/main.cpp. This one is the
// Windows multi-window probe; what it shows is in multiwin.dil.

#include "dil/app/dil_app.h"

#include "multiwin.dil.h"

int dil_main(dil::Application& app)
{
    return app.run<ui::MultiWin>();
}
