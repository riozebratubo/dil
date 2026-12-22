// tools/gaps3/h7/dragout-app: The third gaps round's drag-out test app.

#include "dil/app/dil_app.h"

#include "dragout.dil.h"

int dil_main(dil::Application& app)
{
    return app.run<ui::DragOut>();
}
