// shipdemo: samples/blank's main.cpp, plus the version handed to the screens.

#include "dil/app/dil_app.h"

#include "shipdemo.dil.h"
#include "shipdemo_version.h"

int dil_main(dil::Application& app)
{
    // A global's properties are static: set them before run() builds the screen.
    ui::AppInfo::set_version(SHIPDEMO_VERSION);
    ui::AppInfo::set_versionCode(SHIPDEMO_VERSION_CODE);
    return app.run<ui::Shipdemo>();
}
