// Throwaway probe app for F2: whether a real Canvas element
// builds, links and draws. Kept per the project's intermediary-artifacts
// policy, not a real app.

#include "dil/app/dil_app.h"

#include "canvas_probe.dil.h"

int dil_main(dil::Application& app)
{
    return app.run<ui::CanvasProbe>();
}
