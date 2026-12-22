// Icons -- SVG pictures in a DIL app. All of the C++ there is.

#include "dil/app/dil_app.h"

#include "icons.dil.h"

int dil_main(dil::Application& app)
{
    return app.run<ui::Icons>();
}
