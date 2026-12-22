// samples/links: the app's entry. Everything is on the screen (links_sample.dil).

#include "dil/app/dil_app.h"

#include "links_sample.dil.h"

int dil_main(dil::Application& app)
{
    return app.run<ui::LinksSample>();
}
