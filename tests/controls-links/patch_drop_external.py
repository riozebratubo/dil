"""Teaches DropArea (dil_handlers.h, dil_drop.cpp) to take drags
from other apps. Kept as the record of the edit; run once from the repo root."""
import sys

def patch(path, pairs):
    s = open(path, encoding='utf-8', newline='').read()
    nl = '\r\n' if '\r\n' in s else '\n'
    for a, b in pairs:
        a = a.replace('\n', nl)
        b = b.replace('\n', nl)
        if s.count(a) != 1:
            sys.exit(f'{path}: {s.count(a)} matches for {a[:60]!r}')
        s = s.replace(a, b)
    open(path, 'w', encoding='utf-8', newline='').write(s)

patch('dil/runtime/dil_handlers.h', [
('''// Lands a drop asked for earlier in the frame, once the layout has put the
// dragged thing where the screen shows it. The DropAreas call it as they tick.
void drag_land();
''', '''// Lands a drop asked for earlier in the frame, once the layout has put the
// dragged thing where the screen shows it. The DropAreas call it as they tick.
void drag_land();

// A drag from another app, as the host's drop target hears it
// -- IDropTarget, NSDraggingDestination, XDND, the Wayland data device -- on
// the frame thread, `at` in screen px. Only a DropArea with no `keys` takes
// one. external_drag_over() is whether a DropArea would take it at `at`, for
// the host's cursor; the drop lands at the next tick, as Drag.drop() does,
// and external_drag_drop() says whether anything was there to take it.
void external_drag_enter(Vec2 at);
void external_drag_move(Vec2 at);
void external_drag_leave();
bool external_drag_over(Vec2 at);
bool external_drag_drop(Vec2 at, const std::vector<std::string>& files, const std::string& text);
bool external_drag_active();
'''),
('''    using DragFn  = void (*)(void*, float, float);
    using PlainFn = void (*)(void*);

    DragFn  on_entered          = nullptr;  void* entered_ctx          = nullptr;
    PlainFn on_exited           = nullptr;  void* exited_ctx           = nullptr;
    DragFn  on_position_changed = nullptr;  void* position_changed_ctx = nullptr;
    DragFn  on_dropped          = nullptr;  void* dropped_ctx          = nullptr;

    void tick(const Ctx& c) override;

    // Called by drag_drop() on the area the drag ended over.
    void take_drop(Vec2 at);
''', '''    using DragFn  = void (*)(void*, float, float);
    using PlainFn = void (*)(void*);
    using FilesFn = void (*)(void*, const std::vector<std::string>&);
    using TextFn  = void (*)(void*, const std::string&);

    DragFn  on_entered          = nullptr;  void* entered_ctx          = nullptr;
    PlainFn on_exited           = nullptr;  void* exited_ctx           = nullptr;
    DragFn  on_position_changed = nullptr;  void* position_changed_ctx = nullptr;
    DragFn  on_dropped          = nullptr;  void* dropped_ctx          = nullptr;
    // Another app's drop (external_drag_drop): files as local paths, or text.
    FilesFn on_dropped_files    = nullptr;  void* dropped_files_ctx    = nullptr;
    TextFn  on_dropped_text     = nullptr;  void* dropped_text_ctx     = nullptr;

    void tick(const Ctx& c) override;

    // Called by drag_drop() on the area the drag ended over.
    void take_drop(Vec2 at);
    void take_external_drop(Vec2 at, const std::vector<std::string>& files, const std::string& text);
'''),
])

patch('dil/runtime/dil_drop.cpp', [
('''// Only inside DIL: dragging to another app is the platform's business, and
// nothing here talks to it.
''', '''// Drags from other apps come in through the host's drop target
// (external_drag_*) and land on a DropArea with no `keys`;
// dragging out to another app is not done.
'''),
('''// The topmost DropArea under `at` that takes these keys, or null.
DropArea* area_under(Vec2 at, const std::vector<std::string>& keys)
{
    for (size_t i = areas().size(); i-- > 0;)
    {
        DropArea* const a = areas()[i];
        if (a->laid_out() && a->effective_enabled() && a->frame.contains(at) &&
            keys_match(a->keys, keys))
            return a;
    }
    return nullptr;
}
''', '''// The topmost DropArea under `at` that takes these keys, or null. Another
// app's drag carries no keys and is taken only where none are asked for.
DropArea* area_under(Vec2 at, const std::vector<std::string>& keys, bool external = false)
{
    for (size_t i = areas().size(); i-- > 0;)
    {
        DropArea* const a = areas()[i];
        if (a->laid_out() && a->effective_enabled() && a->frame.contains(at) &&
            (external ? a->keys.empty() : keys_match(a->keys, keys)))
            return a;
    }
    return nullptr;
}

// Another app's drag: where it is, and a drop waiting for the next tick.
struct External
{
    bool                     active = false;
    Vec2                     at{ -1.0e9f, -1.0e9f };
    bool                     dropping = false;
    Vec2                     drop_at{ 0.0f, 0.0f };
    std::vector<std::string> files;
    std::string              text;
};

External& ext()
{
    static External e;
    return e;
}

// The external drop, landed by the first DropArea to tick, as drag_land() is.
void external_land()
{
    External& e = ext();
    if (!e.dropping)
        return;
    e.dropping = false;
    std::vector<std::string> files;
    std::string              text;
    files.swap(e.files);
    text.swap(e.text);
    if (DropArea* const onto = area_under(e.drop_at, {}, true))
        onto->take_external_drop(e.drop_at, files, text);
}
'''),
('''//-----------------------------------------------------------------------------
// DropArea
//-----------------------------------------------------------------------------
''', '''//-----------------------------------------------------------------------------
// Another app's drag
//-----------------------------------------------------------------------------

void external_drag_enter(Vec2 at)
{
    ext().active = true;
    ext().at     = at;
    wake_host();
}

void external_drag_move(Vec2 at)
{
    if (ext().at.x != at.x || ext().at.y != at.y)
        wake_host();
    ext().at = at;
}

void external_drag_leave()
{
    ext().active = false;
    ext().at     = Vec2(-1.0e9f, -1.0e9f);
    wake_host();
}

bool external_drag_over(Vec2 at)
{
    return area_under(at, {}, true) != nullptr;
}

bool external_drag_active()
{
    return ext().active;
}

bool external_drag_drop(Vec2 at, const std::vector<std::string>& files, const std::string& text)
{
    External& e = ext();
    e.active = false;
    e.at     = Vec2(-1.0e9f, -1.0e9f);
    wake_host();
    if (!area_under(at, {}, true))
        return false;
    e.dropping = true;
    e.drop_at  = at;
    e.files    = files;
    e.text     = text;
    return true;
}

//-----------------------------------------------------------------------------
// DropArea
//-----------------------------------------------------------------------------
'''),
('''    drag_land();

    const Vec2 at   = drag_position();
    const bool   over = drag_active() && laid_out() && effective_enabled() &&
                        frame.contains(at) && keys_match(keys, drag_keys());
''', '''    drag_land();
    external_land();

    // Ours, or else another app's: there is only ever one pointer dragging.
    const bool outside = !drag_active() && ext().active;
    const Vec2 at      = outside ? ext().at : drag_position();
    const bool over    = laid_out() && effective_enabled() && frame.contains(at) &&
                         (outside ? keys.empty() : drag_active() && keys_match(keys, drag_keys()));
'''),
('''void DropArea::take_drop(Vec2 at)
{
    contains_drag_ = false;
    if (on_dropped)
        on_dropped(dropped_ctx, at.x - frame.x, at.y - frame.y);
}
''', '''void DropArea::take_drop(Vec2 at)
{
    contains_drag_ = false;
    if (on_dropped)
        on_dropped(dropped_ctx, at.x - frame.x, at.y - frame.y);
}

void DropArea::take_external_drop(Vec2 at, const std::vector<std::string>& files, const std::string& text)
{
    contains_drag_ = false;
    if (on_dropped)
        on_dropped(dropped_ctx, at.x - frame.x, at.y - frame.y);
    if (!files.empty() && on_dropped_files)
        on_dropped_files(dropped_files_ctx, files);
    if (!text.empty() && on_dropped_text)
        on_dropped_text(dropped_text_ctx, text);
}
'''),
])
print('patched')
