// samples/calculatortheme: the app's entry. The screen is calculatortheme.dil;
// the engine behind it is samples/calculator's calc_engine.h.

#include "dil/app/dil_app.h"

#include "calculatortheme.dil.h"

#include <cstdlib>
#include <ctime>

int dil_main(dil::Application& app)
{
    std::srand((unsigned)std::time(nullptr));      // the rand key
    return app.run<ui::CalculatorTheme>();
}
