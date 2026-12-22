// The whole of the Fluent showcase's C++: the screen is all DIL.

#include "dil/app/dil_app.h"

#include "fluent.dil.h"

int dil_main(dil::Application& app)
{
    return app.run<ui::FluentGallery>();
}
