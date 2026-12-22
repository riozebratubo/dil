// ImageFormats: every picture format DIL reads. Nothing but the screen.

#include "dil/app/dil_app.h"

#include "imageformats.dil.h"

int dil_main(dil::Application& app)
{
    return app.run<ui::ImageFormats>();
}
