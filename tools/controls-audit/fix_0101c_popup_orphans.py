# Sixth audit (2027-01-01), item 7, in the runtime: a popup opened beside an
# element (a Menu under its button, a list under its box) goes when that
# element is no longer shown. Looked at once a frame, from the frame tasks --
# not from a Timer in the control, which kept a screen with a menu up from
# ever being at rest (the regress probes' settle()).
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from edit_lib2 import edit

ROOT = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..'))

edit(os.path.join(ROOT, 'dil', 'runtime', 'dil_popup.cpp'), [
    ('''void Popup::open()
{
    if (open_)
        return;
''',
     '''namespace {
void close_orphans();
}

void Popup::open()
{
    if (open_)
        return;
    // (installed once: add_frame_task_hook() takes the same hook only once)
    add_frame_task_hook(&close_orphans);
'''),
    ('''Popup& popup_for(void* owner)
{
''',
     '''namespace {

// A popup placed beside an element that is no longer shown -- its page turned
// under it by a timer or a reply, its box hidden -- goes, as a press outside
// would have sent it: it stayed up over nothing (controls audit 2027-01-01f).
// Run from the frame tasks, before the screen is built: nothing is being laid
// out or drawn, so a handler may close or drop what it likes.
void close_orphans()
{
    bool any = false;
    for (const Owned& o : owned())
        if (o.popup->opened() && o.popup->anchor && !o.popup->anchor->effective_visible())
        {
            any = true;
            break;
        }
    if (!any)
        return;
    const std::vector<Owned> snapshot = owned();
    for (const Owned& o : snapshot)
    {
        bool alive = false;
        for (const Owned& now : owned())
            if (now.popup == o.popup)
            {
                alive = true;
                break;
            }
        if (!alive)
            continue;
        Popup* const p = o.popup;
        if (!p->opened() || !p->anchor || p->anchor->effective_visible())
            continue;
        p->close();
        if (p->on_dismiss)
            p->on_dismiss(p->ctx);
    }
}

} // namespace

Popup& popup_for(void* owner)
{
'''),
])

edit(os.path.join(ROOT, 'dil', 'controls', 'common', 'menu.dil'), [
    ('''    // What it is written in hidden with the menu up -- a page turned under
    // it -- the menu goes too: it stayed, over nothing (controls audit
    // 2027-01-01f). An overlay's own `visible` does not follow what it is
    // written in, so it asks -- as the screen is worked out, not on a timer,
    // which would keep a screen with a menu up from ever being at rest.
    function dil_hostShown() -> bool native {
        return !self.dil_overlay_parent_ || self.dil_overlay_parent_->effective_visible();
    }
    readonly property bool dil_hostGone: control.opened && !control.dil_hostShown()
    onDil_hostGoneChanged: { if control.dil_hostGone { control.close() } }
''',
     '''    // (What it is written in hidden with the menu up -- a page turned under
    // it -- the menu goes too: the runtime's popups see to it, dil_popup.cpp
    // close_orphans(); controls audit 2027-01-01f.)
'''),
])
print('popup orphans edited')
