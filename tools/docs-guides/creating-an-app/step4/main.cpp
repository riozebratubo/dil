// Habits: the C++ entry point. The store is opened before the first frame, so
// the first frame already shows the habits.

#include "dil/app/dil_app.h"

#include "habits.dil.h"
#include "src/bridge.h"

int dil_main(dil::Application& app)
{
    habits::bridge::ensure();
    return app.run<ui::HabitsApp>();
}
