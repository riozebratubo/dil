// The targets guide's entry (docs/TARGETS.md). The same five lines on every
// target: Android's android_main, Windows' wWinMain, the Linux, macOS and iOS
// hosts all bring the platform up and call dil_main.

#include "dil/app/dil_app.h"

#include "targetsguide.dil.h"

int dil_main(dil::Application& app)
{
    return app.run<ui::NotesExporter>();
}
