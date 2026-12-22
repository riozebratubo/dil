"""A Window element's own OS window is a UIA root of its own --
attached when made, answering WM_GETOBJECT, detached when it goes -- and the
app host publishes its tree after each of its frames and feeds the taps a
client asked for into its input. Kept as the record of the edit; run once from
the repo root."""
import sys

def patch(path, pairs):
    s = open(path, encoding='utf-8', newline='').read()
    nl = '\r\n' if '\r\n' in s else '\n'
    for a, b in pairs:
        a = a.replace('\n', nl)
        b = b.replace('\n', nl)
        if s.count(a) != 1:
            sys.exit(f'{path}: {s.count(a)} matches for {a[:70]!r}')
        s = s.replace(a, b)
    open(path, 'w', encoding='utf-8', newline='').write(s)

patch('dil/support/dil_desktop_win32.cpp', [
('''#include "dil/support/dil_desktop.h"
''', '''#include "dil/support/dil_desktop.h"
#include "dil/support/dil_win32_uia.h"
'''),
('''    nw.hwnd = ::CreateWindowExW(ex, g_class, widen(w.title).c_str(), style, x, y, ow, oh, g_owner, nullptr,
                                ::GetModuleHandleW(nullptr), nullptr);
    if (!nw.hwnd)
    {
        if (g_log_name)
            printf("%s: cannot create the Window \\"%s\\"\\n", g_log_name, w.title.c_str());
        return;
    }
    made(nw);''', '''    nw.hwnd = ::CreateWindowExW(ex, g_class, widen(w.title).c_str(), style, x, y, ow, oh, g_owner, nullptr,
                                ::GetModuleHandleW(nullptr), nullptr);
    if (!nw.hwnd)
    {
        if (g_log_name)
            printf("%s: cannot create the Window \\"%s\\"\\n", g_log_name, w.title.c_str());
        return;
    }
    // A UI Automation root of its own: Narrator reads what the Window shows.
    uia::attach(nw.hwnd, widen(w.title).c_str());
    made(nw);'''),
('''    case 't': ::SetWindowTextW(nw->hwnd, widen(w.title).c_str()); return;''',
 '''    case 't':
        ::SetWindowTextW(nw->hwnd, widen(w.title).c_str());
        uia::attach(nw->hwnd, widen(w.title).c_str());
        return;'''),
('''    // Off the list first: its WM_DESTROY finds nothing left to do.
    nw.hwnd     = nullptr;''', '''    if (nw.kind == NativeWin::Kind::Window)
        uia::detach(h);
    // Off the list first: its WM_DESTROY finds nothing left to do.
    nw.hwnd     = nullptr;'''),
('''    case WM_DESTROY:
        if (g_backend.closing && nw->backend)
            g_backend.closing(*nw);''', '''    case WM_DESTROY:
        if (!popup)
            uia::detach(hwnd);
        if (g_backend.closing && nw->backend)
            g_backend.closing(*nw);'''),
('''    NativeWin* nw = win_for(hwnd);
    if (!nw)
        return ::DefWindowProcW(hwnd, msg, wp, lp);
    const bool popup = nw->kind == NativeWin::Kind::Popup;''', '''    NativeWin* nw = win_for(hwnd);
    if (!nw)
        return ::DefWindowProcW(hwnd, msg, wp, lp);
    const bool popup = nw->kind == NativeWin::Kind::Popup;
    // A Window's tree, asked for by Narrator or Inspect.
    if (msg == WM_GETOBJECT && !popup)
    {
        bool          handled = false;
        const LRESULT r       = uia::on_getobject(hwnd, wp, lp, handled);
        if (handled)
            return r;
    }'''),
])

patch('dil/app/dil_app_win32.cpp', [
('''        dil::route_input(wf.ctx, nw->root);
        dil::overlay::layout(wf.ctx);
        dil::end(wf);''', '''        dil::route_input(wf.ctx, nw->root);
        dil::overlay::layout(wf.ctx);
        dil::end(wf);
        // A Window's own UI Automation tree, and the taps a client asked of it
        //; popups are read in their opener's tree.
        if (nw->kind == w32::NativeWin::Kind::Window && nw->w && nw->w->root)
        {
            w32::uia::update(const_cast<dil::Item&>(*nw->w->root), nw->hwnd);
            for (const dil::Vec2& tp : w32::uia::take_taps(nw->hwnd))
            {
                nw->in.changes.push_back({ true, tp.x, tp.y });
                nw->in.changes.push_back({ false, tp.x, tp.y });
                next = true;
            }
        }'''),
])
print('patched')
