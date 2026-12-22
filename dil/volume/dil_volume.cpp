// dil::volume's shared half -- see dil_volume.h. The backends answer level,
// set_level, muted and set_muted; adjust and toggle_muted are made of them.

#include "dil/volume/dil_volume.h"
#include "dil/volume/dil_volume_backend.h"

namespace dil {
namespace volume {

bool available() { return detail::available(); }

int level()
{
    const int v = detail::level();
    return v < 0 ? -1 : (v > 100 ? 100 : v);
}

bool set_level(int percent)
{
    if (percent < 0)
        percent = 0;
    if (percent > 100)
        percent = 100;
    return detail::set_level(percent);
}

bool adjust(int delta)
{
    const int now = level();
    if (now < 0)
        return false;
    if (delta > 0 && muted() == 1)
        set_muted(false);
    // Summed wide: `now + delta` for a delta near INT_MAX (a .dil's int) was
    // signed overflow (review 2026-11-04h); set_level() clamps to 0..100.
    const long long want = (long long)now + delta;
    return set_level(want > 100 ? 100 : want < 0 ? 0 : (int)want);
}

int muted() { return detail::muted(); }

bool set_muted(bool m) { return detail::set_muted(m); }

bool toggle_muted()
{
    const int m = muted();
    if (m < 0)
        return false;
    return set_muted(m == 0);
}

} // namespace volume
} // namespace dil
