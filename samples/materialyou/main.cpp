// The whole of the Material You showcase's C++: the screen is all DIL.

#include "dil/app/dil_app.h"

#include "materialyou.dil.h"

int dil_main(dil::Application& app)
{
    return app.run<ui::MaterialYouGallery>();
}
