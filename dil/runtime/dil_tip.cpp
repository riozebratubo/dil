// DIL - the attached ToolTip's shared host. See dil_tip.h.
#include "dil/runtime/dil_tip.h"

#include <vector>

namespace dil {

namespace {

// One a window: its shared ToolTip.
struct Host
{
    void*       owner = nullptr;
    const Item* where = nullptr;   // what the tip was written in: says whose window it is
    TipShow     show  = nullptr;
    TipHide     hide  = nullptr;
};

struct Hosts
{
    std::vector<Host> all;   // in the order registered: the last is the fallback

    // The item whose tip is up, or wanted: what a `visible: false` from any
    // other item leaves alone; and the host showing it.
    TipAttached* current = nullptr;
    void*        shown_by = nullptr;
};

Hosts& hosts()
{
    static Hosts h;
    return h;
}

// The Window element an item is in; null for the app's own window, and for
// every item while the app has no Window element (no hook installed).
const WindowState* window_of_item(const Item* it)
{
    const WindowOfHook of = window_of_hook();
    return of && it ? of(it) : nullptr;
}

// The host of the window `it` is in, else the one registered last (a window
// with no tip of its own: shown as before there was one a window).
const Host* host_for(const Item* it)
{
    Hosts& h = hosts();
    if (h.all.empty())
        return nullptr;
    const WindowState* w = window_of_item(it);
    for (auto r = h.all.rbegin(); r != h.all.rend(); ++r)
        if (window_of_item(r->where) == w)
            return &*r;
    return &h.all.back();
}

const Host* host_of(void* owner)
{
    for (const Host& x : hosts().all)
        if (x.owner == owner)
            return &x;
    return nullptr;
}

// The tip up now goes down, wherever it is shown.
void hide_current(const Ctx& c)
{
    Hosts& h = hosts();
    const Host* by = host_of(h.shown_by);
    h.current  = nullptr;
    h.shown_by = nullptr;
    if (by && by->hide)
        by->hide(by->owner, c);
}

void show_for(const Ctx& c, TipAttached& t, float after, float stay)
{
    Hosts& h = hosts();
    const Host* x = t.item ? host_for(t.item) : nullptr;
    if (!x || !x->show)
        return;
    // Moving to another window's item: the first window's tip goes down.
    if (h.shown_by && h.shown_by != x->owner)
        hide_current(c);
    h.current  = &t;
    h.shown_by = x->owner;
    x->show(x->owner, c, t.item, t.text, after, stay);
}

void show_for(const Ctx& c, TipAttached& t) { show_for(c, t, t.delay, t.timeout); }

void hide_for(const Ctx& c, TipAttached& t)
{
    if (hosts().current != &t)
        return;
    hide_current(c);
}

TipAttached& attached(Item& it)
{
    // The component gave the item its TipAttached before it wrote anything;
    // this is only the way from the item to it.
    return *it.tip;
}

} // namespace

TipAttached::~TipAttached()
{
    if (hosts().current == this)
        hide_current(Ctx{});
}

void tip_host(void* owner, const Item* where, TipShow show, TipHide hide)
{
    Hosts& h = hosts();
    // Registered again: the old entry goes. Windows are told apart only when a
    // tip is shown (a Window's own state may not exist yet as its tip is
    // made); then the last registered of a window's hosts is the one used.
    for (auto it = h.all.begin(); it != h.all.end();)
        it = it->owner == owner ? h.all.erase(it) : it + 1;
    if (h.shown_by == owner)
    {
        h.current  = nullptr;
        h.shown_by = nullptr;
    }
    Host x;
    x.owner = owner;
    x.where = where;
    x.show  = show;
    x.hide  = hide;
    h.all.push_back(x);
}

void tip_host_drop(void* owner)
{
    Hosts& h = hosts();
    for (auto it = h.all.begin(); it != h.all.end();)
        it = it->owner == owner ? h.all.erase(it) : it + 1;
    if (h.shown_by == owner)
    {
        h.current  = nullptr;
        h.shown_by = nullptr;
    }
}

void tip_text(const Ctx& c, Item& it, const std::string& text)
{
    TipAttached& t = attached(it);
    if (t.text == text)
        return;
    t.text = text;
    t.item = &it;
    // Said while it is up (or waiting out its delay): the tip reads the new
    // words at once, and only that. It was a fresh showing: a tip that had
    // timed out came back up, and one that was up had its timeout restarted
    // on every change -- a readout's tip never went away (review 2026-11-21d).
    Hosts& h = hosts();
    if (t.visible && h.current == &t)
        if (const Host* x = host_of(h.shown_by); x && x->show)
            x->show(x->owner, c, t.item, t.text, kTipWordsOnly, 0.0f);
}

void tip_visible(const Ctx& c, Item& it, bool visible)
{    TipAttached& t = attached(it);
    t.item = &it;
    if (t.visible == visible)
        return;
    t.visible = visible;
    if (visible)
        show_for(c, t);
    else
        hide_for(c, t);
}

void tip_delay(const Ctx&, Item& it, float ms)
{
    TipAttached& t = attached(it);
    t.item  = &it;
    t.delay = ms;
}

void tip_timeout(const Ctx&, Item& it, float ms)
{
    TipAttached& t = attached(it);
    t.item    = &it;
    t.timeout = ms > 0.0f ? ms : 0.0f;
}

void tip_show(const Ctx& c, Item& it, const std::string& text, float ms)
{
    TipAttached& t = attached(it);
    t.item    = &it;
    t.text    = text;
    t.visible = true;
    // Now, not after the delay: what was asked for is a showing.
    show_for(c, t, 0.0f, ms >= 0.0f ? ms : t.timeout);
}

void tip_hide(const Ctx& c, Item& it)
{
    TipAttached& t = attached(it);
    t.item    = &it;
    t.visible = false;
    hide_for(c, t);
}

} // namespace dil
