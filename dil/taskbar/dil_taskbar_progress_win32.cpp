// dil::taskbar_progress on Windows: ITaskbarList3 on a window's taskbar button
// (see dil_taskbar_progress.h).
//
// A button exists only once the shell has made it: on the window's first
// showing, again after the window was hidden (to the tray) and shown, and for
// every window when Explorer restarts. The shell says so with the registered
// "TaskbarButtonCreated" message, which the host's window procedures hand to
// dil::desktop::win32::taskbar_button_message(); the hook installed here puts
// back what that window shows (dil_taskbar_progress.cpp keeps it). A call made
// before the button exists simply waits for that message.
//
// An elevated app does not get the message from a non-elevated Explorer unless
// its window lets it through (ChangeWindowMessageFilterEx), done once per window.

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <objbase.h>
#include <shobjidl.h>

#include <algorithm>
#include <cmath>
#include <vector>

#include "dil/runtime/dil_window.h"
#include "dil/support/dil_desktop_win32.h"
#include "dil/taskbar/dil_taskbar_progress_backend.h"

#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "user32.lib")

namespace dil {
namespace taskbar_progress {
namespace detail {

namespace w32 = dil::desktop::win32;

namespace {

ITaskbarList3*    g_list      = nullptr;
bool              g_tried     = false;
ULONGLONG         g_tried_at  = 0;
bool              g_hooked    = false;
std::vector<HWND> g_filtered;   // windows that let "TaskbarButtonCreated" through

void drop_list()
{
    if (g_list)
        g_list->Release();
    g_list  = nullptr;
    g_tried = false;
}

// The shell's taskbar, made once; a failure (no Explorer running) is tried
// again, at most every two seconds.
ITaskbarList3* list()
{
    if (g_tried && !g_list && ::GetTickCount64() - g_tried_at >= 2000)
        g_tried = false;
    if (!g_tried)
    {
        g_tried    = true;
        g_tried_at = ::GetTickCount64();
        // The frame thread has COM already (an STA, for drag and drop).
        const HRESULT co = ::CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        (void)co;
        ITaskbarList3* l = nullptr;
        if (SUCCEEDED(::CoCreateInstance(CLSID_TaskbarList, nullptr, CLSCTX_INPROC_SERVER, IID_ITaskbarList3,
                                         (void**)&l)) && l)
        {
            if (SUCCEEDED(l->HrInit()))
                g_list = l;
            else
                l->Release();
        }
    }
    return g_list;
}

void let_message_through(HWND h)
{
    g_filtered.erase(std::remove_if(g_filtered.begin(), g_filtered.end(),
                                    [](HWND x) { return !::IsWindow(x); }),
                     g_filtered.end());
    if (std::find(g_filtered.begin(), g_filtered.end(), h) != g_filtered.end())
        return;
    g_filtered.push_back(h);
    if (const UINT id = w32::taskbar_button_created_id())
        ::ChangeWindowMessageFilterEx(h, id, MSGFLT_ALLOW, nullptr);
}

void show(HWND h, const State& s)
{
    ITaskbarList3* l = list();
    if (!l || !h)
        return;
    switch (s.mode)
    {
    case Mode::None:
        l->SetProgressState(h, TBPF_NOPROGRESS);
        break;
    case Mode::Indeterminate:
        l->SetProgressState(h, TBPF_INDETERMINATE);
        break;
    case Mode::Normal:
    case Mode::Paused:
    case Mode::Error:
    {
        // The value first: SetProgressValue turns a bar that was not up, or
        // indeterminate, normal -- the state after it then holds.
        const ULONGLONG done = (ULONGLONG)std::llround(s.value * 100.0);
        l->SetProgressValue(h, done, 10000);
        l->SetProgressState(h, s.mode == Mode::Paused  ? TBPF_PAUSED
                               : s.mode == Mode::Error ? TBPF_ERROR
                                                       : TBPF_NORMAL);
        break;
    }
    }
}

// "TaskbarButtonCreated" for `h`: the button is new, and the taskbar object
// may be one of an Explorer that has gone -- made afresh, then what the window
// shows is put back.
void on_button(HWND h)
{
    const WindowState* w = w32::window_for_hwnd(h);
    if (!w)
        return;
    const State s = current(w);
    if (s.mode == Mode::None)
        return;
    drop_list();
    show(h, s);
}

} // namespace

bool available() { return true; }

void apply(const WindowState* w, const State& s)
{
    if (!g_hooked)
    {
        g_hooked = true;
        w32::set_taskbar_button_hook(&on_button);
    }
    const HWND h = w32::hwnd_for_window(w);
    if (!h)
        return;   // not up yet: its button's message shows it
    let_message_through(h);
    show(h, s);
}

void forget(const WindowState*) {}

} // namespace detail
} // namespace taskbar_progress
} // namespace dil
