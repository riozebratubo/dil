// The whole of the neu showcase's C++: the screen is all DIL.

#include "dil/app/dil_app.h"

#include "neu.dil.h"

int dil_main(dil::Application& app)
{
    return app.run<ui::NeuGallery>();
}
