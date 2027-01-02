// Where the files go, then the settings, the database, the theme and the app font, started
// before the first frame by bridge::ensure(). The window, its icon and the font file (FONTS in
// CMakeLists.txt) are DIL's to do.

#include "dil/app/dil_app.h"
#include "dil/platform/dil_platform.h"

#include "main.dil.h"
#include "src/app_paths.h"
#include "src/bridge.h"

int dil_main(dil::Application& app)
{
    skeleton::app_paths::set_data_dir(dil::platform::files_dir());

    skeleton::bridge::ensure();
    return app.run<ui::Main>();
}
