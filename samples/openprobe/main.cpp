// A file handed to the app -- a double-click in Explorer, "Open with", a second
// launch with a path -- reaches this hook on the frame thread. Here it is only
// logged and shown; an app's opens the book.

#include "dil/app/dil_app.h"
#include "dil/platform/dil_platform.h"
#include "dil/runtime/dil_log.h"

#include "openprobe.dil.h"

namespace {

void on_open(const std::string& path)
{
    dil::log_info("openprobe", "asked to open %s", path.c_str());
}

} // namespace

int dil_main(dil::Application& app)
{
    dil::platform::set_open_file_hook(&on_open);
    return app.run<ui::OpenProbe>();
}
