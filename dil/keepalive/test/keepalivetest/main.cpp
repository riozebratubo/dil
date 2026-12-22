// keepalivetest: starts dil::keepalive watching MediaStore's pictures, with a
// task that only says it ran, and says what the background helpers answer --
// all in logcat under the tag "kat", which keepalive-device-test.ps1 reads.

#include "dil/app/dil_app.h"
#include "dil/keepalive/dil_keepalive.h"
#include "dil/runtime/dil_log.h"
#include "dil/work/dil_work.h"

#include "kat.dil.h"

#include <atomic>

namespace {

std::atomic<int> g_runs{ 0 };

dil::work::Result beat(dil::work::Task&)
{
    dil::log_info("kat", "task ran %d", ++g_runs);
    return dil::work::Result::Success;
}

DIL_TASK("kat.beat", beat);

} // namespace

int dil_main(dil::Application& app)
{
    dil::keepalive::Options o;
    o.task            = "kat.beat";
    o.title           = "keepalivetest";
    o.text            = "Watching pictures";
    o.watch_uris      = { "content://media/external/images/media" };
    o.delay_ms        = 500;
    o.restart_on_boot = false;
    const bool started = dil::keepalive::start(o);
    dil::log_info("kat", "helpers available=%d started=%d battery_exempt=%d vendor=%s",
                  dil::keepalive::available() ? 1 : 0, started ? 1 : 0, dil::keepalive::battery_exempt() ? 1 : 0,
                  dil::keepalive::vendor_screen().c_str());
    return app.run<ui::Kat>();
}
