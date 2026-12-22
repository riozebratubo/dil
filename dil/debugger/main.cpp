// DILdbg: the screen is dildbg.dil, the work dil/debugger/src.
#include "dil/app/dil_app.h"

#include "dildbg.dil.h"

int dil_main(dil::Application& app)
{
    return app.run<ui::Dildbg>();
}
