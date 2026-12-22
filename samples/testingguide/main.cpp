// Splitter, the app docs/TESTING.md tests. The only thing main.cpp adds to the
// lines every DIL app has is where the database goes.

#include "dil/app/dil_app.h"
#include "dil/platform/dil_platform.h"

#include "app_state.h"
#include "splitter.dil.h"

int dil_main(dil::Application& app)
{
    app::dir = dil::platform::files_dir();
    return app.run<ui::Splitter>();
}
