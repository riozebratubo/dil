// The whole of the guide's C++, apart from ui/chartview.cpp (step 6): the
// screen is ui/guide.dil, and `step` picks which page of docs/GRAPHICS.md it
// shows (`dil-preview --set step=5`).

#include "dil/app/dil_app.h"

#include "guide.dil.h"

int dil_main(dil::Application& app)
{
    return app.run<ui::GraphicsGuide>();
}
