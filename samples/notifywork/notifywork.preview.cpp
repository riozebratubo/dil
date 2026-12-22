// What notifywork.dil needs from the app, supplied for the preview. The
// preview compiles neither main.cpp nor tasks.cpp; dil::notify there logs and
// toasts, and dil::work schedules nothing (see dil_work_none.cpp).

#include "notifywork_app.h"

namespace app {
State state;
} // namespace app
