// DIL - which row is swiped open. See dil_swipe.h.

#include "dil/runtime/dil_swipe.h"
#include "dil/runtime/dil_input.h"

namespace dil {

namespace {

void*  g_open                      = nullptr;
void (*g_close)(void*, const Ctx&) = nullptr;

} // namespace

namespace {

// Back and Escape close a row that is open, after any popup above it.
bool close_open_row(const Ctx& c)
{
    return swipe_close_open(c);
}

} // namespace

void swipe_opened(void* row, const Ctx& c, void (*close)(void*, const Ctx&))
{
    overlay::set_back_key(&close_open_row, overlay::kBackRankSwipe);
    if (g_open && g_open != row && g_close)
    {
        void* was = g_open;
        void (*shut)(void*, const Ctx&) = g_close;
        g_open  = nullptr;   // before the call: closing says nothing back here
        g_close = nullptr;
        shut(was, c);
    }
    g_open  = row;
    g_close = close;
}

void swipe_left(void* row)
{
    if (g_open == row)
    {
        g_open  = nullptr;
        g_close = nullptr;
    }
}

bool swipe_any_open()
{
    return g_open != nullptr && g_close != nullptr;
}

bool swipe_close_open(const Ctx& c)
{
    if (!g_open || !g_close)
        return false;
    void* was = g_open;
    void (*shut)(void*, const Ctx&) = g_close;
    g_open  = nullptr;
    g_close = nullptr;
    shut(was, c);
    return true;
}

} // namespace dil
