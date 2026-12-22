#include "dil/app/dil_app.h"
#include "flowprobe.dil.h"

int dil_main(dil::Application& app)
{
    return app.run<ui::FlowProbe>();
}
