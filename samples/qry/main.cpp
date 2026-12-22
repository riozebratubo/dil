// The Queries sample: an app whose SQL is declared in a .qry file.
//
// The one thing main.cpp adds to the five lines every DIL app has is where the
// database goes: the app's internal storage, which is private to it and needs
// no permission.

#include "dil/app/dil_app.h"
#include "dil/platform/dil_platform.h"

#include "qry.dil.h"
#include "qry_app.h"

int dil_main(dil::Application& app)
{
    app::dir = dil::platform::files_dir();
    return app.run<ui::Qry>();
}
