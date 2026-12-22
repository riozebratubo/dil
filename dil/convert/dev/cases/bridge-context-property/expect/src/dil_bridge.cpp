// Written by qt2dil; see dil_bridge.h.
#include "dil_bridge.h"

#include "globals.dil.h"

namespace dil_compat {

// Backend: Backend::instance()
Backend& inst_Backend()
{
    return Backend::instance();
}

static int rev_Backend = 0;
static void publish_Backend()
{
    Backend& o = inst_Backend();
    (void)o;
    ui::Backend::set_greeting(o.greeting());
    ui::Backend::set_count(static_cast<int>(o.count()));
}

void install_bridge()
{
    static bool installed = false;
    if (installed)
        return;
    installed = true;
    publish_Backend();
    {
        Backend& o = inst_Backend();
        (void)o;
        o.greetingChanged.connect([]() {
            publish_Backend();
            ui::Backend::set_revision(++rev_Backend);
            ui::Backend::greetingChanged();
        });
        o.countChanged.connect([]() {
            publish_Backend();
            ui::Backend::set_revision(++rev_Backend);
            ui::Backend::countChanged();
        });
    }
}

} // namespace dil_compat
