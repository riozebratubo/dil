// The SQL sample: an app that keeps data in SQLite through dil::sql.
//
// The one thing main.cpp adds to the five lines every DIL app has is where the
// database goes: the app's internal storage, which is private to it and needs
// no permission.

#include "dil/app/dil_app.h"
#include "dil/platform/dil_platform.h"

#include "sql.dil.h"
#include "sql_app.h"

int dil_main(dil::Application& app)
{
    app::dir = dil::platform::files_dir();
    return app.run<ui::Sql>();
}
