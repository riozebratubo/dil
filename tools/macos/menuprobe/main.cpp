#include "dil/app/dil_app.h"

#include "menuprobe.dil.h"

int dil_main(dil::Application& app)
{
    return app.run<ui::Menuprobe>();
}
