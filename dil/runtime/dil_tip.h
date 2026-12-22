// DIL - the attached ToolTip: `ToolTip.text`, `ToolTip.visible`,
// `ToolTip.delay` and `ToolTip.timeout`, written on any item.
//
//     ToolButton {
//         id: copy
//         ToolTip.visible: copy.hovered
//         ToolTip.text: "Copy"
//     }
//
// There is one tip per window that every item's attached properties point at,
// and so does DIL: a `ToolTip { shared: true }` in the window (an
// ApplicationWindow holds one) registers itself here as the host, and an item
// that writes `ToolTip.visible` asks the host to show its text under the item
// -- after `ToolTip.delay` -- and to take it away again when the value goes
// false, the item goes away, or another item's tip is wanted.
//
// What an item writes is kept beside it, in the TipAttached its component
// holds; an item that writes none of them has none, and a screen that never
// does links none of this.
#pragma once

#include "dil/runtime/dil.h"

#include <string>

namespace dil {

struct TipAttached
{
    std::string text;
    float       delay   = -1.0f;   // ms; < 0 is the tip's own default
    float       timeout = 0.0f;    // ms; 0 (a written -1) is until visible goes false
    bool        visible = false;
    Item*       item    = nullptr;

    TipAttached() = default;
    TipAttached(const TipAttached&) = delete;
    TipAttached& operator=(const TipAttached&) = delete;
    ~TipAttached();
};

// What the shared tip does: show `text` for `target`, after `after` ms and
// for `stay` ms (0: until hidden), and go away. Both are given the frame's
// context, as every function of a component is.
using TipShow = void (*)(void* host, const Ctx&, Item* target, const std::string& text,
                         float after, float stay);

// `after` for new words only: the item's ToolTip.text changed while its tip is
// the one up or waiting. The host takes the words and nothing else -- a tip
// that timed out or was pressed away stays down, and one that is up keeps its
// timeout running, as setting the text does.
constexpr float kTipWordsOnly = -2.0f;
using TipHide = void (*)(void* host, const Ctx&);

// Makes `host` the tip of the window `where` is in (the item the shared
// ToolTip was written in; null: the app's own window). Every window -- the
// ApplicationWindow and each Window element -- holds one; an item's tip is
// shown by the host of its own window, else by the one registered last.
// Registering again for the same window replaces that window's host;
// dropping a host leaves the other windows' alone.
void tip_host(void* host, const Item* where, TipShow show, TipHide hide);
void tip_host_drop(void* host);

// What an item's attached properties say, as its bindings write them.
void tip_text(const Ctx& c, Item& it, const std::string& text);
void tip_visible(const Ctx& c, Item& it, bool visible);
void tip_delay(const Ctx& c, Item& it, float ms);
void tip_timeout(const Ctx& c, Item& it, float ms);

// The attached ToolTip.show(text, timeout) and ToolTip.hide(), called from a
// handler: the shared tip up about `it` now with `text`, for `ms` (< 0: the
// item's ToolTip.timeout, which left alone is until hidden), and taken down.
void tip_show(const Ctx& c, Item& it, const std::string& text, float ms);
void tip_hide(const Ctx& c, Item& it);

} // namespace dil
