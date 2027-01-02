# Eighth controls audit (2027-01-01), the runtime's part: whether an item can
# be seen at all (dil::sight, for the controls that move by themselves), a
# focused read-only editor that no longer wakes the screen every second, and a
# clipboard of the process's own for the editors of a dil::test screen.
#
#     python tools/controls-audit/fix_0101e_runtime.py
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from edit_lib2 import edit

R = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', 'dil')


def r(*p):
    return os.path.join(R, *p)


# ---- dil::sight -------------------------------------------------------------
edit(r('runtime', 'dil.h'), [
    ('''void add_frame_task_hook(void (*run)());
void run_frame_tasks();
''', '''void add_frame_task_hook(void (*run)());
void run_frame_tasks();

// Whether any of an item can be seen: shown (effective_visible()), not
// see-through to nothing (an opacity of 0 on it or on anything holding it),
// and not wholly outside something that clips it or outside its window -- a
// page of a SwipeView that is not the one up, a row scrolled out of a list.
// `visible` alone says none of the last two, and a control that moves by
// itself (a BusyIndicator, an indeterminate ProgressBar, a Skeleton) kept the
// whole screen drawing sixty times a second where nobody could see it
// (controls audit 2027-01-01g). Under a rotation, a scale or a `transform:`
// the frames say too little, and the answer is yes.
//
// watch() has `told` called when the answer changes -- looked at as every
// frame ends, so with the places this frame's layout gave -- and once at the
// first look if it is false; forget() before `ctx` goes away. The controls'
// SightProbe (controls/common/sight_probe.dil) is what calls these.
namespace sight {
typedef void (*ToldFn)(void* ctx, bool seen);
bool seen(const Item& item);
void watch(Item* item, ToldFn told, void* ctx);
void forget(void* ctx);
void look();   // dil::end()'s
} // namespace sight
'''),
])

edit(r('runtime', 'dil.cpp'), [
    ('''void end(Frame& f)
{
    const double end_t0 = phase_clock_ms();
''', '''//-----------------------------------------------------------------------------
// dil::sight (dil.h)
//-----------------------------------------------------------------------------

namespace sight {

namespace {
struct Watch
{
    Item*  item;
    ToldFn told;
    void*  ctx;
    bool   seen;
};
std::vector<Watch>& watches()
{
    static std::vector<Watch> v;
    return v;
}
} // namespace

bool seen(const Item& item)
{
    if (!item.effective_visible())
        return false;
    bool        turned = false;
    const Item* top    = &item;
    for (const Item* it = &item; it; it = it->parent)
    {
        if (it->opacity <= 0.0f)
            return false;
        if (it->transformed())
            turned = true;
        top = it;
    }
    const Rect r = item.frame;
    // Not placed yet, or drawn somewhere its frame does not say.
    if (turned || r.w <= 0.0f || r.h <= 0.0f)
        return true;
    for (const Item* it = item.parent; it; it = it->parent)
    {
        // What clips, and the tree's root: its window.
        if (!it->clips() && it != top)
            continue;
        const Rect& c = it->frame;
        if (c.w <= 0.0f || c.h <= 0.0f)
            continue;
        if (r.x >= c.x + c.w || r.x + r.w <= c.x || r.y >= c.y + c.h || r.y + r.h <= c.y)
            return false;
    }
    return true;
}

void watch(Item* item, ToldFn told, void* ctx)
{
    if (!item || !told)
        return;
    for (Watch& w : watches())
        if (w.ctx == ctx)
        {
            w.item = item;
            w.told = told;
            return;
        }
    watches().push_back({ item, told, ctx, true });
}

void forget(void* ctx)
{
    std::vector<Watch>& v = watches();
    for (size_t i = v.size(); i-- > 0;)
        if (v[i].ctx == ctx)
            v.erase(v.begin() + (ptrdiff_t)i);
}

void look()
{
    std::vector<Watch>& v = watches();
    bool told_any = false;
    // By index: what is told writes a property, and must not be trusted to
    // leave the list alone.
    for (size_t i = 0; i < v.size(); ++i)
    {
        const bool now = seen(*v[i].item);
        if (now == v[i].seen)
            continue;
        v[i].seen = now;
        const ToldFn told = v[i].told;
        void* const  ctx  = v[i].ctx;
        told(ctx, now);
        told_any = true;
    }
    // What was told wrote a property between two builds: the next one reads it.
    if (told_any)
        want_next_frame();
}

} // namespace sight

void end(Frame& f)
{
    // Who can be seen, with the places this frame gave them (dil::sight).
    sight::look();
    const double end_t0 = phase_clock_ms();
'''),
])

# ---- a read-only editor, and the editors' clipboard -------------------------
edit(r('runtime', 'dil_text_edit.h'), [
    ('''std::string clipboard_text();
void        set_clipboard_text(const std::string& text);
''', '''std::string clipboard_text();
void        set_clipboard_text(const std::string& text);

// A clipboard of the process's own for the editors, in place of the system's:
// what a dil::test screen turns on, so that a test's Ctrl+C neither replaces
// what the person at the machine had copied nor reads what another test, or
// another program, put there (controls audit 2027-01-01g: a probe's copy took
// the place of the user's, and a busy clipboard made its pastes come back
// empty). private_text() is what was last copied, for a test to look at or
// to set.
namespace clipboard {
void         set_private(bool on);
bool         is_private();
std::string& private_text();
} // namespace clipboard
'''),
])

edit(r('runtime', 'dil_textinput.cpp'), [
    ('''bool clip_has_text()
{
    bool has = false;
''', '''bool g_private_clip = false;

// The editors' clipboard: the system's, or the process's own (clipboard::set_private).
std::string clip_get()
{
    return g_private_clip ? clipboard::private_text() : clipboard_text();
}
void clip_put(const std::string& text)
{
    if (g_private_clip)
        clipboard::private_text() = text;
    else
        set_clipboard_text(text);
}

bool clip_has_text()
{
    if (g_private_clip)
        return !clipboard::private_text().empty();
    bool has = false;
'''),
    ('''} // namespace

namespace {

const double kBlinkHalf''', '''} // namespace

namespace clipboard {
void set_private(bool on) { g_private_clip = on; }
bool is_private() { return g_private_clip; }
std::string& private_text()
{
    static std::string text;
    return text;
}
} // namespace clipboard

namespace {

const double kBlinkHalf'''),
    ('''        if (!read_only)
            want_frame_at(blink_from_ + (floor((c.time - blink_from_) / kBlinkHalf) + 1.0) * kBlinkHalf);
        else
            want_frame_at(pasted_look_ + kPasteLook);
    }

    const bool focused = active_focus();
    if (focused && c.time - pasted_look_ >= kPasteLook)
''', '''        // One that is read only has no caret and can paste nothing
        // (can_paste()): it asks for no frame at all. It asked for the look
        // at the clipboard, once a second for as long as it had the focus --
        // a SpinBox's number after a click on it, a read-only field (controls
        // audit 2027-01-01g).
        if (!read_only)
            want_frame_at(blink_from_ + (floor((c.time - blink_from_) / kBlinkHalf) + 1.0) * kBlinkHalf);
    }

    const bool focused = active_focus();
    if (focused && !read_only && c.time - pasted_look_ >= kPasteLook)
'''),
])
edit(r('runtime', 'dil_textinput.cpp'), [
    ('set_clipboard_text(replaced_for_clipboard(selected_text(), copy_replace));',
     'clip_put(replaced_for_clipboard(selected_text(), copy_replace));'),
    ('clean(utf32_of(clipboard_text()))', 'clean(utf32_of(clip_get()))'),
], count=2)

edit(r('test', 'dil_test_screen.cpp'), [
    ('''#include "dil/runtime/dil_after.h"
''', '''#include "dil/runtime/dil_after.h"
#include "dil/runtime/dil_text_edit.h"
'''),
    ('''    prepare_screen(opts_.scale);
    // This screen's clock is its own: its first frame is the program's first.
    dil::reset_frame_origin();
}
''', '''    prepare_screen(opts_.scale);
    // This screen's clock is its own: its first frame is the program's first.
    dil::reset_frame_origin();
    // ...and so is its editors' clipboard: a test's copy and paste stay out
    // of the system's (dil_text_edit.h).
    dil::clipboard::set_private(true);
}
'''),
])
print('ok')
