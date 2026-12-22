"""On X11: XDND (version 5) on the main window. Kept as the
record of the edit; run once from the repo root. Compiled at the next Linux
build (none here)."""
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

P = 'dil/support/linux/dil_desktop_x11.cpp'
patch(P, [
('''        Atom wm_protocols, wm_delete, net_wm_ping, net_wm_name, utf8, net_wm_state, fullscreen, max_h, max_v,
            hidden, net_wm_pid, wm_class, net_wm_type, type_normal, clipboard, targets, text, incr, dil_clip;
    } atoms_ = {};
''', '''        Atom wm_protocols, wm_delete, net_wm_ping, net_wm_name, utf8, net_wm_state, fullscreen, max_h, max_v,
            hidden, net_wm_pid, wm_class, net_wm_type, type_normal, clipboard, targets, text, incr, dil_clip;
        // XDND: drags from other apps.
        Atom xdnd_aware, xdnd_enter, xdnd_position, xdnd_status, xdnd_leave, xdnd_drop, xdnd_finished,
            xdnd_selection, xdnd_copy, xdnd_type_list, uri_list, text_plain_utf8, text_plain, dil_dnd;
    } atoms_ = {};

    // The XDND drag over the main window, if one is.
    ::Window  dnd_source_ = 0;
    long      dnd_version_ = 0;
    Atom      dnd_type_ = 0;        // what a drop would ask for: uri-list or text
    bool      dnd_entered_ = false;  // external_drag_enter() said, at the first position
    dil::Vec2 dnd_at_{ 0.0f, 0.0f };
    void dnd_message(const XClientMessageEvent& m);
    void dnd_status(bool take);
    void dnd_selection(const XSelectionEvent& s);
'''),
('''    atoms_.dil_clip     = atom("DIL_CLIPBOARD");
''', '''    atoms_.dil_clip     = atom("DIL_CLIPBOARD");
    atoms_.xdnd_aware      = atom("XdndAware");
    atoms_.xdnd_enter      = atom("XdndEnter");
    atoms_.xdnd_position   = atom("XdndPosition");
    atoms_.xdnd_status     = atom("XdndStatus");
    atoms_.xdnd_leave      = atom("XdndLeave");
    atoms_.xdnd_drop       = atom("XdndDrop");
    atoms_.xdnd_finished   = atom("XdndFinished");
    atoms_.xdnd_selection  = atom("XdndSelection");
    atoms_.xdnd_copy       = atom("XdndActionCopy");
    atoms_.xdnd_type_list  = atom("XdndTypeList");
    atoms_.uri_list        = atom("text/uri-list");
    atoms_.text_plain_utf8 = atom("text/plain;charset=utf-8");
    atoms_.text_plain      = atom("text/plain");
    atoms_.dil_dnd         = atom("DIL_DND");
'''),
('''    x_->XChangeProperty(dpy_, xwin_, atoms_.net_wm_type, XA_ATOM, 32, PropModeReplace, (unsigned char*)&atoms_.type_normal, 1);
''', '''    x_->XChangeProperty(dpy_, xwin_, atoms_.net_wm_type, XA_ATOM, 32, PropModeReplace, (unsigned char*)&atoms_.type_normal, 1);
    // XDND 5: files and text dragged in from other apps, onto a DropArea.
    {
        const Atom version = 5;
        x_->XChangeProperty(dpy_, xwin_, atoms_.xdnd_aware, XA_ATOM, 32, PropModeReplace, (unsigned char*)&version, 1);
    }
'''),
('''    case ClientMessage:
        if (ev.xclient.message_type == atoms_.wm_protocols)''', '''    case ClientMessage:
        if (ev.xclient.window == xwin_ &&
            (ev.xclient.message_type == atoms_.xdnd_enter || ev.xclient.message_type == atoms_.xdnd_position ||
             ev.xclient.message_type == atoms_.xdnd_leave || ev.xclient.message_type == atoms_.xdnd_drop))
        {
            dnd_message(ev.xclient);
            W->wants_frame = true;
        }
        else if (ev.xclient.message_type == atoms_.wm_protocols)'''),
('''    case SelectionNotify:
        clip_arrived_ = true;
        break;''', '''    case SelectionNotify:
        if (ev.xselection.selection == atoms_.xdnd_selection)
        {
            dnd_selection(ev.xselection);
            W->wants_frame = true;
        }
        else
            clip_arrived_ = true;
        break;'''),
('''void X11Display::shutdown()
{''', '''//-----------------------------------------------------------------------------
// XDND: drags from other apps
//-----------------------------------------------------------------------------
//
// The source sends Enter (its types), Position (root coordinates) as the
// pointer moves, then Leave or Drop; each Position is answered with Status,
// the Drop with a selection request and then Finished. File managers offer
// text/uri-list, editors text.

void X11Display::dnd_status(bool take)
{
    XEvent e{};
    e.xclient.type         = ClientMessage;
    e.xclient.display      = dpy_;
    e.xclient.window       = dnd_source_;
    e.xclient.message_type = atoms_.xdnd_status;
    e.xclient.format       = 32;
    e.xclient.data.l[0]    = (long)xwin_;
    e.xclient.data.l[1]    = (take ? 1 : 0) | 2;   // 2: send positions even inside the same rectangle
    e.xclient.data.l[4]    = take ? (long)atoms_.xdnd_copy : 0;
    x_->XSendEvent(dpy_, dnd_source_, False, NoEventMask, &e);
    x_->XFlush(dpy_);
}

void X11Display::dnd_message(const XClientMessageEvent& m)
{
    if (m.message_type == atoms_.xdnd_enter)
    {
        dnd_source_  = (::Window)m.data.l[0];
        dnd_version_ = (m.data.l[1] >> 24) & 0xFF;
        dnd_type_    = 0;
        dnd_entered_ = false;
        std::vector<Atom> types;
        if (m.data.l[1] & 1)
        {
            Atom           type;
            int            fmt;
            unsigned long  n, left;
            unsigned char* data = nullptr;
            if (x_->XGetWindowProperty(dpy_, dnd_source_, atoms_.xdnd_type_list, 0, 1024, False, XA_ATOM, &type, &fmt,
                                       &n, &left, &data) == Success && data)
            {
                for (unsigned long i = 0; i < n; ++i)
                    types.push_back(((Atom*)data)[i]);
                x_->XFree(data);
            }
        }
        else
            for (int i = 2; i < 5; ++i)
                if (m.data.l[i])
                    types.push_back((Atom)m.data.l[i]);
        for (Atom want : { atoms_.uri_list, atoms_.utf8, atoms_.text_plain_utf8, atoms_.text_plain })
            for (Atom t : types)
                if (!dnd_type_ && t == want)
                    dnd_type_ = want;
        return;
    }
    if ((::Window)m.data.l[0] != dnd_source_)
        return;
    if (m.message_type == atoms_.xdnd_position)
    {
        const int rx = (int)((m.data.l[2] >> 16) & 0xFFFF), ry = (int)(m.data.l[2] & 0xFFFF);
        int       wx = 0, wy = 0;
        ::Window  child = 0;
        x_->XTranslateCoordinates(dpy_, root_, xwin_, rx, ry, &wx, &wy, &child);
        dnd_at_ = dil::Vec2((float)wx, (float)wy);
        if (dnd_type_)
        {
            if (!dnd_entered_)
                dil::external_drag_enter(dnd_at_);
            else
                dil::external_drag_move(dnd_at_);
            dnd_entered_ = true;
        }
        dnd_status(dnd_type_ && dil::external_drag_over(dnd_at_));
    }
    else if (m.message_type == atoms_.xdnd_leave)
    {
        if (dnd_entered_)
            dil::external_drag_leave();
        dnd_entered_ = false;
        dnd_source_  = 0;
    }
    else if (m.message_type == atoms_.xdnd_drop)
    {
        if (!dnd_type_ || !dil::external_drag_over(dnd_at_))
        {
            if (dnd_entered_)
                dil::external_drag_leave();
            dnd_entered_ = false;
            XEvent e{};
            e.xclient.type         = ClientMessage;
            e.xclient.display      = dpy_;
            e.xclient.window       = dnd_source_;
            e.xclient.message_type = atoms_.xdnd_finished;
            e.xclient.format       = 32;
            e.xclient.data.l[0]    = (long)xwin_;
            x_->XSendEvent(dpy_, dnd_source_, False, NoEventMask, &e);
            x_->XFlush(dpy_);
            dnd_source_ = 0;
            return;
        }
        // The data comes as a SelectionNotify (dnd_selection()).
        const Time t = dnd_version_ >= 1 ? (Time)m.data.l[2] : CurrentTime;
        x_->XDeleteProperty(dpy_, xwin_, atoms_.dil_dnd);
        x_->XConvertSelection(dpy_, atoms_.xdnd_selection, dnd_type_, atoms_.dil_dnd, xwin_, t);
        x_->XFlush(dpy_);
    }
}

void X11Display::dnd_selection(const XSelectionEvent& s)
{
    std::string body;
    if (s.property != None)
    {
        Atom           type;
        int            fmt;
        unsigned long  n, left;
        unsigned char* data = nullptr;
        if (x_->XGetWindowProperty(dpy_, xwin_, atoms_.dil_dnd, 0, 1 << 24, True, AnyPropertyType, &type, &fmt, &n,
                                   &left, &data) == Success && data)
        {
            if (fmt == 8)
                body.assign((const char*)data, (size_t)n);
            x_->XFree(data);
        }
    }
    std::vector<std::string> files;
    std::string              text;
    if (dnd_type_ == atoms_.uri_list)
    {
        size_t at = 0;
        while (at < body.size())
        {
            size_t end = body.find('\\n', at);
            if (end == std::string::npos)
                end = body.size();
            std::string line = body.substr(at, end - at);
            at = end + 1;
            if (!line.empty() && line.back() == '\\r')
                line.pop_back();
            if (line.empty() || line[0] == '#')
                continue;
            if (line.compare(0, 7, "file://") == 0)
            {
                std::string path;
                for (size_t i = 7; i < line.size(); ++i)
                {
                    if (line[i] == '%' && i + 2 < line.size())
                    {
                        path += (char)strtol(line.substr(i + 1, 2).c_str(), nullptr, 16);
                        i += 2;
                    }
                    else
                        path += line[i];
                }
                const size_t slash = path.find('/');   // file://host/path: the host goes
                files.push_back(slash == std::string::npos ? path : path.substr(slash));
            }
            else if (text.empty())
                text = line;
        }
    }
    else
        text = body;
    const bool took = dil::external_drag_drop(dnd_at_, files, text);
    dnd_entered_ = false;
    if (dnd_source_)
    {
        XEvent e{};
        e.xclient.type         = ClientMessage;
        e.xclient.display      = dpy_;
        e.xclient.window       = dnd_source_;
        e.xclient.message_type = atoms_.xdnd_finished;
        e.xclient.format       = 32;
        e.xclient.data.l[0]    = (long)xwin_;
        e.xclient.data.l[1]    = took ? 1 : 0;
        e.xclient.data.l[2]    = took ? (long)atoms_.xdnd_copy : 0;
        x_->XSendEvent(dpy_, dnd_source_, False, NoEventMask, &e);
        x_->XFlush(dpy_);
    }
    dnd_source_ = 0;
}

void X11Display::shutdown()
{'''),
])
print('patched')
