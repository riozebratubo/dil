// TaskbarProgress: everything is in taskbarprogress.dil.

#include "dil/app/dil_app.h"

#include "taskbarprogress.dil.h"

int dil_main(dil::Application& app)
{
    return app.run<ui::TaskbarProgress>();
}
