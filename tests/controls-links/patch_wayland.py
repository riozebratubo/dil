"""On Wayland: drags from other apps through the wl_data_device
the clipboard already has. Kept as the record of the edit; run once from the
repo root. Compiled at the next Linux build (none here)."""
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

P = 'dil/support/linux/dil_desktop_wayland.cpp'
patch(P, [
('''    void on_source_send(const char* mime, int fd);
    void on_source_cancelled(wl_data_source* src);
''', '''    void on_source_send(const char* mime, int fd);
    void on_source_cancelled(wl_data_source* src);
    // Another app's drag over the main window.
    void on_dnd_enter(uint32_t serial, wl_surface* surf, double x, double y, wl_data_offer* offer);
    void on_dnd_motion(double x, double y);
    void on_dnd_leave();
    void on_dnd_drop();
    void dnd_answer();
    std::string read_offer(wl_data_offer* offer, const char* mime);
'''),
('''    wl_data_offer*         selection_ = nullptr;
''', '''    wl_data_offer*         selection_ = nullptr;
    // The drag over the main window, if one is: its offer, what it carries, where it is (px).
    wl_data_offer*         dnd_offer_  = nullptr;
    uint32_t               dnd_serial_ = 0;
    const char*            dnd_mime_   = nullptr;   // what a drop would read: uri-list or text
    dil::Vec2              dnd_at_{ 0.0f, 0.0f };
'''),
('''const wl_data_device_listener kDataDevice = {
    [](void* d, wl_data_device*, wl_data_offer* o) { D(d)->on_data_offer(o); },
    [](void*, wl_data_device*, uint32_t, wl_surface*, wl_fixed_t, wl_fixed_t, wl_data_offer*) {},   // enter (dnd)
    [](void*, wl_data_device*) {},                                                                    // leave
    [](void*, wl_data_device*, uint32_t, wl_fixed_t, wl_fixed_t) {},                                  // motion
    [](void*, wl_data_device*) {},                                                                    // drop
    [](void* d, wl_data_device*, wl_data_offer* o) { D(d)->on_selection(o); },
};''', '''const wl_data_device_listener kDataDevice = {
    [](void* d, wl_data_device*, wl_data_offer* o) { D(d)->on_data_offer(o); },
    [](void* d, wl_data_device*, uint32_t serial, wl_surface* s, wl_fixed_t x, wl_fixed_t y, wl_data_offer* o) {
        D(d)->on_dnd_enter(serial, s, wl_fixed_to_double(x), wl_fixed_to_double(y), o);
    },
    [](void* d, wl_data_device*) { D(d)->on_dnd_leave(); },
    [](void* d, wl_data_device*, uint32_t, wl_fixed_t x, wl_fixed_t y) {
        D(d)->on_dnd_motion(wl_fixed_to_double(x), wl_fixed_to_double(y));
    },
    [](void* d, wl_data_device*) { D(d)->on_dnd_drop(); },
    [](void* d, wl_data_device*, wl_data_offer* o) { D(d)->on_selection(o); },
};'''),
('''    wl_data_offer* keep = offer;
    for (const OfferInfo& o : offers_)
        if (o.offer != keep)
            wl_data_offer_destroy(o.offer);
    OfferInfo mine{ nullptr, {} };
    for (const OfferInfo& o : offers_)
        if (o.offer == keep)
            mine = o;
    offers_.clear();
    if (mine.offer)
        offers_.push_back(mine);''', '''    wl_data_offer* keep = offer;
    for (const OfferInfo& o : offers_)
        if (o.offer != keep && o.offer != dnd_offer_)
            wl_data_offer_destroy(o.offer);
    std::vector<OfferInfo> kept;
    for (const OfferInfo& o : offers_)
        if (o.offer == keep || (dnd_offer_ && o.offer == dnd_offer_))
            kept.push_back(o);
    offers_.swap(kept);'''),
('''    if (!pick)
        return std::string();
    int fds[2];
    if (pipe2(fds, O_CLOEXEC) != 0)
        return std::string();
    wl_data_offer_receive(selection_, pick, fds[1]);
    wl::lib().wl_display_flush(display_);
    close(fds[1]);''', '''    if (!pick)
        return std::string();
    return read_offer(selection_, pick);
}

// What an offer holds as `mime`, through a pipe its owner writes into; not
// waited on for ever (a client that never answers).
std::string WaylandDisplay::read_offer(wl_data_offer* offer, const char* mime)
{
    int fds[2];
    if (pipe2(fds, O_CLOEXEC) != 0)
        return std::string();
    wl_data_offer_receive(offer, mime, fds[1]);
    wl::lib().wl_display_flush(display_);
    close(fds[1]);'''),
('''//-----------------------------------------------------------------------------
// Windows of Window elements: second toplevels, parented to the main one
//-----------------------------------------------------------------------------''', '''//-----------------------------------------------------------------------------
// Drags from other apps
//-----------------------------------------------------------------------------
//
// Over the main window only, whose px are the ones DropAreas are laid out in.
// File managers offer text/uri-list (file:// URIs, one a line); editors and
// browsers text. What the drag carries is read at the drop.

void WaylandDisplay::dnd_answer()
{
    if (!dnd_offer_)
        return;
    const bool take = dnd_mime_ && dil::external_drag_over(dnd_at_);
    wl_data_offer_accept(dnd_offer_, dnd_serial_, take ? dnd_mime_ : nullptr);
    if (wl_data_offer_get_version(dnd_offer_) >= 3)
        wl_data_offer_set_actions(dnd_offer_, take ? WL_DATA_DEVICE_MANAGER_DND_ACTION_COPY : 0,
                                  take ? WL_DATA_DEVICE_MANAGER_DND_ACTION_COPY : 0);
}

void WaylandDisplay::on_dnd_enter(uint32_t serial, wl_surface* surf, double x, double y, wl_data_offer* offer)
{
    if (!offer || window_for_surface(surf) != &win_)
    {
        if (offer)
            wl_data_offer_accept(offer, serial, nullptr);
        return;
    }
    dnd_offer_  = offer;
    dnd_serial_ = serial;
    dnd_mime_   = nullptr;
    for (const OfferInfo& o : offers_)
        if (o.offer == offer)
        {
            for (const std::string& m : o.mimes)
                if (m == "text/uri-list")
                    dnd_mime_ = "text/uri-list";
            for (const char* want : kTextMimes)
                if (!dnd_mime_)
                    for (const std::string& m : o.mimes)
                        if (m == want)
                        {
                            dnd_mime_ = want;
                            break;
                        }
        }
    dnd_at_ = dil::Vec2((float)(x * win_.scale), (float)(y * win_.scale));
    if (dnd_mime_)
        dil::external_drag_enter(dnd_at_);
    dnd_answer();
    win_.wants_frame = true;
}

void WaylandDisplay::on_dnd_motion(double x, double y)
{
    if (!dnd_offer_)
        return;
    dnd_at_ = dil::Vec2((float)(x * win_.scale), (float)(y * win_.scale));
    if (dnd_mime_)
        dil::external_drag_move(dnd_at_);
    dnd_answer();
    win_.wants_frame = true;
}

void WaylandDisplay::on_dnd_leave()
{
    if (!dnd_offer_)
        return;
    if (dnd_mime_)
        dil::external_drag_leave();
    for (size_t i = 0; i < offers_.size(); ++i)
        if (offers_[i].offer == dnd_offer_ && dnd_offer_ != selection_)
        {
            wl_data_offer_destroy(dnd_offer_);
            offers_.erase(offers_.begin() + (long)i);
            break;
        }
    dnd_offer_ = nullptr;
    dnd_mime_  = nullptr;
    win_.wants_frame = true;
}

void WaylandDisplay::on_dnd_drop()
{
    if (!dnd_offer_ || !dnd_mime_)
    {
        on_dnd_leave();
        return;
    }
    const std::string body = read_offer(dnd_offer_, dnd_mime_);
    std::vector<std::string> files;
    std::string              text;
    if (!strcmp(dnd_mime_, "text/uri-list"))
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
            std::string path;
            if (line.compare(0, 7, "file://") == 0)
            {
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
                text = line;   // a link dragged from a browser
        }
    }
    else
        text = body;
    const bool took = dil::external_drag_drop(dnd_at_, files, text);
    if (wl_data_offer_get_version(dnd_offer_) >= 3 && took)
        wl_data_offer_finish(dnd_offer_);
    dnd_mime_ = nullptr;   // the drop said what happened: leave() only lets the offer go
    on_dnd_leave();
}

//-----------------------------------------------------------------------------
// Windows of Window elements: second toplevels, parented to the main one
//-----------------------------------------------------------------------------'''),
])
print('patched')
