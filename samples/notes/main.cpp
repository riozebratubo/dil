// Notes has no C++ of its own: the whole app is notes.dil and note_row.dil.
// This is the five lines every DIL app writes, and all of them.

#include "dil/app/dil_app.h"

#include "notes.dil.h"

int dil_main(dil::Application& app)
{
    return app.run<ui::Notes>();
}
