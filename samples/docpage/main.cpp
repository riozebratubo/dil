// DocPage's whole C++ entry point: the chapter is baked into
// chapter_data.cpp and set onto the screen from Component.onCompleted, so
// this file needs nothing at all beyond the usual three lines.

#include "dil/app/dil_app.h"

#include "docpage.dil.h"

int dil_main(dil::Application& app)
{
    return app.run<ui::DocPage>();
}
