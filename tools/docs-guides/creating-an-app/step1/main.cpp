// Habits: the whole C++ entry point, for now.

#include "dil/app/dil_app.h"

#include "habits.dil.h"

int dil_main(dil::Application& app)
{
    return app.run<ui::Habits>();
}
