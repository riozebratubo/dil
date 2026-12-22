// Pickprobe's C++: the host, and nothing else (see blank/main.cpp).

#include "dil/app/dil_app.h"

#include "pickprobe.dil.h"

int dil_main(dil::Application& app)
{
    return app.run<ui::Pickprobe>();
}
