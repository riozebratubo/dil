// The whole of a DIL app's C++: see samples/blank/main.cpp. This one is the
// complex-text probe; what it shows is in complextext.dil.

#include "dil/app/dil_app.h"

#include "complextext.dil.h"

int dil_main(dil::Application& app)
{
    return app.run<ui::ComplexText>();
}
