// The perf guide's host: nothing but the screen. The slow work it moves off the
// frame thread is src/work.cpp.

#include "dil/app/dil_app.h"

#include "perfguide.dil.h"

int dil_main(dil::Application& app)
{
    return app.run<ui::PerfGuide>();
}
