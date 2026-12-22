// The accessibility guide's worked example (docs/ACCESSIBILITY.md). All of it
// is in the .dil files; the C++ only starts the screen.

#include "dil/app/dil_app.h"

#include "a11yguide.dil.h"

int dil_main(dil::Application& app)
{
    return app.run<ui::A11yguide>();
}
