// Tapes: the app's whole C++ entry point. The studio (src/studio.h) starts
// before the first frame, so the memo list is there when the page shows.

#include "dil/app/dil_app.h"

#include "tapes.dil.h"
#include "src/studio.h"

int dil_main(dil::Application& app)
{
    tapes::ensure();
    return app.run<ui::Tapes>();
}
