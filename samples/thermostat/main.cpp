// The thermostat: an embedded app is a dil_main() like any other.
#include "dil/app/dil_app.h"

#include "thermostat.dil.h"

int dil_main(dil::Application& app)
{
    return app.run<ui::Thermostat>();
}
