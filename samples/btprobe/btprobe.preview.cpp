// What btprobe.dil needs from the app, supplied for the preview.
//
// The preview does not compile main.cpp, so app::state is defined here, and
// the rows' translation unit is compiled in beside the screen. dil::bt in the
// preview is the stub (dil/bt/dil_bt_none.cpp): power says "unsupported" and
// everything started fails with that, which is what the screen then shows.

#include "btprobe_app.h"

#include "btprobe_rows.cpp"

namespace app {
State state;
} // namespace app
