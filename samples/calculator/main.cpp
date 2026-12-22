// samples/calculator: the app's entry. The screen is calculator.dil; the
// engine behind it is calc_engine.h.

#include "dil/app/dil_app.h"

#include "calculator.dil.h"

#include <cstdlib>
#include <ctime>

int dil_main(dil::Application& app)
{
    std::srand((unsigned)std::time(nullptr));      // the rand key
    return app.run<ui::Calculator>();
}
