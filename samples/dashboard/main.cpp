// samples/dashboard: the app's entry. Everything is on the screen
// (dashboard.dil) and in its documents (layouts/).

#include "dil/app/dil_app.h"

#include "dashboard.dil.h"

int dil_main(dil::Application& app)
{
    return app.run<ui::Dashboard>();
}
