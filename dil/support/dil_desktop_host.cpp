#include "dil/support/dil_desktop_host.h"

#include "dil/runtime/dil_keycodes.h"

#include <time.h>

namespace dil {
namespace desktop {
namespace host {

double now_seconds()
{
    timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    static const double start = (double)ts.tv_sec + (double)ts.tv_nsec * 1e-9;
    return (double)ts.tv_sec + (double)ts.tv_nsec * 1e-9 - start;
}

//-----------------------------------------------------------------------------
// Pointer input
//-----------------------------------------------------------------------------

void feed_pointer(PointerInput& in, uint8_t& held, dil::Vec2& at, bool& hovering, double t,
                  dil::input::Session* session)
{
    if (in.cancel)
    {
        in.cancel = false;
        in.changes.clear();
        if (held)
        {
            dil::input::cancel(t, session);
            held = 0;
        }
    }
    for (const PointerInput::Change& c : in.changes)
    {
        const uint8_t b = c.button ? c.button : dil::kLeftButton;
        if (c.down)
        {
            if (held)
                continue;
            if (c.mods >= 0)
                dil::input::set_held_modifiers(c.mods, session);
            dil::input::press(0, c.x, c.y, t, dil::PointerDevice::Mouse, b, 1.0f, session);
            held     = b;
            at       = dil::Vec2(c.x, c.y);
            hovering = false;
        }
        else
        {
            if (held != b)
                continue;
            if (c.x != at.x || c.y != at.y)
                dil::input::move(0, c.x, c.y, t, dil::PointerDevice::Mouse, 1.0f, session);
            dil::input::release(0, c.x, c.y, t, dil::PointerDevice::Mouse, b, session);
            held = 0;
            at   = dil::Vec2(c.x, c.y);
        }
    }
    in.changes.clear();

    if (in.valid && (in.x != at.x || in.y != at.y))
    {
        if (held)
            dil::input::move(0, in.x, in.y, t, dil::PointerDevice::Mouse, 1.0f, session);
        else
        {
            dil::input::hover(in.x, in.y, t, dil::PointerDevice::Mouse, session);
            hovering = true;
        }
        at = dil::Vec2(in.x, in.y);
    }

    if (in.wheel_x != 0.0f || in.wheel_y != 0.0f)
    {
        dil::input::wheel(in.x, in.y, in.wheel_x, in.wheel_y, t, session);
        in.wheel_x = in.wheel_y = 0.0f;
    }
}

//-----------------------------------------------------------------------------
// Delivering keys
//-----------------------------------------------------------------------------

namespace {
KeyFilter g_key_filter = nullptr;
}

void set_key_filter(KeyFilter f) { g_key_filter = f; }

namespace {
bool (*g_session_blocked)(const dil::input::Session*) = nullptr;
} // namespace

void set_session_blocked(bool (*fn)(const dil::input::Session*))
{
    g_session_blocked = fn;
}

uint32_t deliver_key(int key, int mods, const char* text, bool down, bool repeat, double t,
                     dil::input::Session* session)
{
    if (!key)
        return 0;
    if (down && g_session_blocked && g_session_blocked(session))
        return 0;
    if (g_key_filter && g_key_filter(key, mods, down, repeat))
        return 0;
    return dil::input::key(down, key, mods, down && key != dil::keys::Key_Back && text ? text : "", repeat, t,
                           session);
}

void deliver_back_button(bool down, double t, dil::input::Session* session)
{
    dil::input::key(down, dil::keys::Key_Back, 0, "", false, t, session);
}

} // namespace host
} // namespace desktop
} // namespace dil
