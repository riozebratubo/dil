// The remembered strap, in dil::settings: the same file `persist property`
// writes, so it survives the app being killed and is identical on the phone
// and on the desktop. Three keys of Pulse's own; a key dilc does not generate
// is left alone by everything else that shares the file.

#include "pulse_link.h"

#include "dil/runtime/dil_settings.h"

namespace pulse {

namespace {

const char kAddress[] = "pulse.device.address";
const char kName[]    = "pulse.device.name";
const char kBound[]   = "pulse.device.bound";

class SettingsStore : public DeviceStore
{
public:
    SavedDevice load() override
    {
        SavedDevice d;
        d.address = dil::settings::get_string(kAddress, "");
        d.name    = dil::settings::get_string(kName, "");
        d.bound   = dil::settings::get_bool(kBound, false);
        return d;
    }

    void save(const SavedDevice& d) override
    {
        // Written through at once (temp file + rename), so a kill right after
        // a connect still remembers the strap.
        dil::settings::set_string(kAddress, d.address);
        dil::settings::set_string(kName, d.name);
        dil::settings::set_bool(kBound, d.bound);
    }
};

} // namespace

DeviceStore& settings_store()
{
    static SettingsStore store;
    return store;
}

} // namespace pulse
