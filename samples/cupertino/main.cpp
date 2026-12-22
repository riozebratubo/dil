// The whole of the Cupertino showcase's C++: the screen is all DIL.

#include "dil/app/dil_app.h"

#include "cupertino.dil.h"

int dil_main(dil::Application& app)
{
    return app.run<ui::CupertinoGallery>();
}
