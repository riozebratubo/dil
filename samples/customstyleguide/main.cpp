// Custom Style Guide -- the sample behind docs/CUSTOM_CONTROLS_AND_STYLES.md.
// The whole app is its .dil files; this only runs the screen.

#include "dil/app/dil_app.h"

#include "main.dil.h"

int dil_main(dil::Application& app)
{
    return app.run<ui::CustomStyleGuide>();
}
