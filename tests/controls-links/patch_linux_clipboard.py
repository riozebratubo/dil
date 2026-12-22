"""On Linux: the clipboard beyond text through the display
backends -- the MIME types it offers, one of them read, several put at once --
on X11 and Wayland. Kept as the record of the edit; run once from the repo
root. Compiled at the next Linux build (none here)."""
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

patch('dil/support/linux/dil_dl_x11.h', [
('''    F(XSetSelectionOwner) F(XGetSelectionOwner) F(XConvertSelection) F(XDeleteProperty)                          \\''',
'''    F(XSetSelectionOwner) F(XGetSelectionOwner) F(XConvertSelection) F(XDeleteProperty)                          \\
    F(XGetAtomName)                                                                          \\'''),
])

patch('dil/support/linux/dil_desktop_linux.h', [
('''    // Clipboard text (L9). Empty when none.
    virtual std::string clipboard_text() = 0;
    virtual void        set_clipboard_text(const std::string& text) = 0;
''', '''    // Clipboard text (L9). Empty when none.
    virtual std::string clipboard_text() = 0;
    virtual void        set_clipboard_text(const std::string& text) = 0;
    // Beyond text: the MIME types the clipboard offers, one of them read, and several put
    // at once as one clipboard (MIME type, bytes).
    virtual std::vector<std::string> clipboard_types() = 0;
    virtual bool clipboard_read(const std::string& mime, std::string& out) = 0;
    virtual void clipboard_put(const std::vector<std::pair<std::string, std::string>>& items) = 0;
'''),
])

X = 'dil/support/linux/dil_desktop_x11.cpp'
patch(X, [
('''    std::string  clip_text_;       // the clipboard, while we own it
''', '''    std::string  clip_text_;       // the clipboard, while we own it
    std::vector<std::pair<Atom, std::string>> clip_items_;   // ...beyond text (C5): each target's bytes
    bool convert_clipboard(Atom target, std::string& out, Atom* type = nullptr);
'''),
('''    case SelectionClear:
        clip_owner_ = false;
        clip_text_.clear();
        break;''', '''    case SelectionClear:
        clip_owner_ = false;
        clip_text_.clear();
        clip_items_.clear();
        break;'''),
('''void X11Display::set_clipboard_text(const std::string& text)
{
    clip_text_  = text;
    clip_owner_ = true;''', '''void X11Display::set_clipboard_text(const std::string& text)
{
    clip_text_  = text;
    clip_items_.clear();
    clip_owner_ = true;'''),
('''        if (r.target == atoms_.targets)
        {
            Atom t[] = { atoms_.targets, atoms_.utf8, XA_STRING, atoms_.text };
            x_->XChangeProperty(dpy_, r.requestor, prop, XA_ATOM, 32, PropModeReplace, (unsigned char*)t, 4);
            reply.xselection.property = prop;
        }
        else if (r.target == atoms_.utf8 || r.target == XA_STRING || r.target == atoms_.text)''', '''        if (r.target == atoms_.targets)
        {
            std::vector<Atom> t;
            t.push_back(atoms_.targets);
            if (clip_items_.empty())
                t.insert(t.end(), { atoms_.utf8, XA_STRING, atoms_.text });
            for (const auto& it : clip_items_)
                t.push_back(it.first);
            x_->XChangeProperty(dpy_, r.requestor, prop, XA_ATOM, 32, PropModeReplace, (unsigned char*)t.data(),
                                (int)t.size());
            reply.xselection.property = prop;
        }
        else if (!clip_items_.empty())
        {
            for (const auto& it : clip_items_)
                if (it.first == r.target)
                {
                    x_->XChangeProperty(dpy_, r.requestor, prop, it.first, 8, PropModeReplace,
                                        (const unsigned char*)it.second.data(), (int)it.second.size());
                    reply.xselection.property = prop;
                    break;
                }
        }
        else if (r.target == atoms_.utf8 || r.target == XA_STRING || r.target == atoms_.text)'''),
('''std::string X11Display::clipboard_text()
{
    if (clip_owner_)
        return clip_text_;
    if (x_->XGetSelectionOwner(dpy_, atoms_.clipboard) == None)
        return std::string();
    clip_arrived_ = false;
    x_->XDeleteProperty(dpy_, xwin_, atoms_.dil_clip);
    x_->XConvertSelection(dpy_, atoms_.clipboard, atoms_.utf8, atoms_.dil_clip, xwin_, CurrentTime);''', '''std::string X11Display::clipboard_text()
{
    if (clip_owner_)
        return clip_text_;
    std::string out;
    convert_clipboard(atoms_.utf8, out);
    return out;
}

std::vector<std::string> X11Display::clipboard_types()
{
    std::vector<std::string> out;
    if (clip_owner_)
    {
        if (clip_items_.empty())
            out.push_back("text/plain;charset=utf-8");
        for (const auto& it : clip_items_)
            if (char* n = x_->XGetAtomName(dpy_, it.first))
            {
                out.push_back(n);
                x_->XFree(n);
            }
        return out;
    }
    std::string raw;
    Atom        type = None;
    if (!convert_clipboard(atoms_.targets, raw, &type) || raw.size() % sizeof(Atom) != 0)
        return out;
    // Format-32 property data comes back as longs, one per atom.
    const Atom* a = (const Atom*)raw.data();
    for (size_t i = 0; i < raw.size() / sizeof(Atom); ++i)
        if (char* n = x_->XGetAtomName(dpy_, a[i]))
        {
            out.push_back(n);
            x_->XFree(n);
        }
    return out;
}

bool X11Display::clipboard_read(const std::string& mime, std::string& out)
{
    const Atom want = x_->XInternAtom(dpy_, mime.c_str(), False);
    if (clip_owner_)
    {
        for (const auto& it : clip_items_)
            if (it.first == want)
            {
                out = it.second;
                return true;
            }
        return false;
    }
    return convert_clipboard(want, out) && !out.empty();
}

void X11Display::clipboard_put(const std::vector<std::pair<std::string, std::string>>& items)
{
    clip_items_.clear();
    clip_text_.clear();
    for (const auto& it : items)
        clip_items_.push_back({ x_->XInternAtom(dpy_, it.first.c_str(), False), it.second });
    clip_owner_ = true;
    x_->XSetSelectionOwner(dpy_, atoms_.clipboard, xwin_, CurrentTime);
    x_->XFlush(dpy_);
}

// The clipboard converted to `target` by its owner, into `out` (format 8 as bytes, format 32 as the longs
// the property holds).
bool X11Display::convert_clipboard(Atom target, std::string& out, Atom* type_out)
{
    if (x_->XGetSelectionOwner(dpy_, atoms_.clipboard) == None)
        return false;
    clip_arrived_ = false;
    x_->XDeleteProperty(dpy_, xwin_, atoms_.dil_clip);
    x_->XConvertSelection(dpy_, atoms_.clipboard, target, atoms_.dil_clip, xwin_, CurrentTime);'''),
('''        const double left = until - now_seconds();
        if (left <= 0.0)
            return std::string();
        if (x_->XPending(dpy_) == 0)
        {
            struct pollfd p = { fd_, POLLIN, 0 };
            if (poll(&p, 1, (int)(left * 1000.0) + 1) <= 0)
                return std::string();
        }
        XEvent ev;
        x_->XNextEvent(dpy_, &ev);
        handle(ev);
    }
    std::string out;
    Atom           type;
    int            fmt;
    unsigned long  n, left;
    unsigned char* data = nullptr;
    if (x_->XGetWindowProperty(dpy_, xwin_, atoms_.dil_clip, 0, 1 << 24, True, AnyPropertyType, &type, &fmt, &n, &left,
                               &data) == Success &&
        data)
    {
        // INCR (a transfer in pieces) is not read: a clipboard that big is not text a field holds.
        if (type != atoms_.incr && fmt == 8)
            out.assign((const char*)data, (size_t)n);
        x_->XFree(data);
    }
    return out;
}''', '''        const double left = until - now_seconds();
        if (left <= 0.0)
            return false;
        if (x_->XPending(dpy_) == 0)
        {
            struct pollfd p = { fd_, POLLIN, 0 };
            if (poll(&p, 1, (int)(left * 1000.0) + 1) <= 0)
                return false;
        }
        XEvent ev;
        x_->XNextEvent(dpy_, &ev);
        handle(ev);
    }
    Atom           type;
    int            fmt;
    unsigned long  n, left;
    unsigned char* data = nullptr;
    bool           got  = false;
    if (x_->XGetWindowProperty(dpy_, xwin_, atoms_.dil_clip, 0, 1 << 24, True, AnyPropertyType, &type, &fmt, &n, &left,
                               &data) == Success &&
        data)
    {
        // INCR (a transfer in pieces) is not read: what is that big is not what a screen pastes.
        if (type != atoms_.incr && (fmt == 8 || fmt == 32))
        {
            out.assign((const char*)data, (size_t)n * (fmt == 32 ? sizeof(long) : 1));
            got = true;
        }
        if (type_out)
            *type_out = type;
        x_->XFree(data);
    }
    return got;
}'''),
('''    std::string clipboard_text() override;
    void        set_clipboard_text(const std::string& text) override;''', '''    std::string clipboard_text() override;
    void        set_clipboard_text(const std::string& text) override;
    std::vector<std::string> clipboard_types() override;
    bool clipboard_read(const std::string& mime, std::string& out) override;
    void clipboard_put(const std::vector<std::pair<std::string, std::string>>& items) override;'''),
])

W = 'dil/support/linux/dil_desktop_wayland.cpp'
patch(W, [
('''    std::string clipboard_text() override;
    void        set_clipboard_text(const std::string& text) override;''', '''    std::string clipboard_text() override;
    void        set_clipboard_text(const std::string& text) override;
    std::vector<std::string> clipboard_types() override;
    bool clipboard_read(const std::string& mime, std::string& out) override;
    void clipboard_put(const std::vector<std::pair<std::string, std::string>>& items) override;
    std::vector<std::pair<std::string, std::string>> source_items_;   // what we offer beyond text (C5)'''),
('''void WaylandDisplay::on_source_send(const char*, int fd)
{
    // Short text goes straight into the pipe; a long one, which could block this thread on a slow reader, goes
    // from a thread of its own.
    const std::string text = source_text_;''', '''void WaylandDisplay::on_source_send(const char* mime, int fd)
{
    // Short text goes straight into the pipe; a long one, which could block this thread on a slow reader, goes
    // from a thread of its own. Beyond text, the item of that type.
    std::string text = source_text_;
    for (const auto& it : source_items_)
        if (mime && it.first == mime)
            text = it.second;'''),
('''void WaylandDisplay::set_clipboard_text(const std::string& text)
{
    if (!data_mgr_ || !data_dev_)
        return;''', '''void WaylandDisplay::set_clipboard_text(const std::string& text)
{
    if (!data_mgr_ || !data_dev_)
        return;
    source_items_.clear();'''),
('''std::string WaylandDisplay::clipboard_text()
{''', '''std::vector<std::string> WaylandDisplay::clipboard_types()
{
    std::vector<std::string> out;
    if (source_)
    {
        if (source_items_.empty())
            out.push_back("text/plain;charset=utf-8");
        for (const auto& it : source_items_)
            out.push_back(it.first);
        return out;
    }
    for (const OfferInfo& o : offers_)
        if (o.offer == selection_)
            out = o.mimes;
    return out;
}

bool WaylandDisplay::clipboard_read(const std::string& mime, std::string& out)
{
    if (source_)
    {
        for (const auto& it : source_items_)
            if (it.first == mime)
            {
                out = it.second;
                return true;
            }
        return false;
    }
    if (!selection_)
        return false;
    out = read_offer(selection_, mime.c_str());
    return !out.empty();
}

void WaylandDisplay::clipboard_put(const std::vector<std::pair<std::string, std::string>>& items)
{
    if (!data_mgr_ || !data_dev_ || items.empty())
        return;
    if (source_)
    {
        wl_data_source_destroy(source_);
        source_ = nullptr;
    }
    source_items_ = items;
    source_text_.clear();
    source_ = wl_data_device_manager_create_data_source(data_mgr_);
    wl_data_source_add_listener(source_, &kDataSource, this);
    for (const auto& it : source_items_)
        wl_data_source_offer(source_, it.first.c_str());
    wl_data_device_set_selection(data_dev_, source_, input_serial_);
    wl::lib().wl_display_flush(display_);
}

std::string WaylandDisplay::clipboard_text()
{'''),
])
print('patched')
