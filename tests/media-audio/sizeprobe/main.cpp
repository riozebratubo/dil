// The size probe's entry (tests/media-audio/size-variants.ps1).
#include "dil/app/dil_app.h"
#include "probe.dil.h"
int dil_main(dil::Application& app) { return app.run<ui::Probe>(); }
