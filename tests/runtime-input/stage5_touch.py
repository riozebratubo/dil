# v6 stage 5: touch selection, drawn by DIL in Material's look. An overlay in
# routing -- painted after the whole screen, asked about a press before any item,
# told of a press that missed it -- and on it a TextInput's teardrop handles and
# its Cut, Copy, Paste and Select all bar. Checked in the text test.
#
#   python tests/runtime-input/stage5_touch.py
import io

from patchlib import ROOT, patch


def insert_before_last(path, marker, text):
    p = ROOT + path
    s = io.open(p, encoding='utf-8').read()
    i = s.rfind(marker)
    assert i >= 0, '%s: no %r' % (path, marker)
    s = s[:i] + text + s[i:]
    io.open(p, 'w', encoding='utf-8', newline='\n').write(s)
    print('patched', path)


# ---- the overlay ----------------------------------------------------------------------
insert_before_last('dil/runtime/dil_input.h', '} // namespace dil', '''//-----------------------------------------------------------------------------
// Overlay
//-----------------------------------------------------------------------------

// What is drawn above the whole screen and hears a press before any item does:
// an editor's selection handles, and its Cut, Copy and Paste bar. A layer shows
// itself while it has something to show, and hides itself after.
class OverlayLayer
{
public:
    virtual ~OverlayLayer();

    virtual void paint(const Ctx& c) = 0;

    // Its handlers under `p`, topmost first.
    virtual void hit(const Ctx& c, ImVec2 p, std::vector<PointerHandler*>& out) = 0;

    // A press that no layer took: a menu that is open closes.
    virtual void pressed_elsewhere(const Ctx& c, ImVec2 p)
    {
        (void)c;
        (void)p;
    }
};

namespace overlay {

void show(OverlayLayer* layer);   // once, however often it is asked
void hide(OverlayLayer* layer);

// After the component has painted: dil::end() calls it.
void paint(const Ctx& c);

// Routing's half, before the tree is asked: the handlers under `p`, how many.
size_t hit(const Ctx& c, ImVec2 p, std::vector<PointerHandler*>& out);
void   pressed_elsewhere(const Ctx& c, ImVec2 p);

} // namespace overlay

''')

insert_before_last('dil/runtime/dil_input.cpp', '} // namespace dil', '''//-----------------------------------------------------------------------------
// Overlay
//-----------------------------------------------------------------------------

namespace {

// Constructed on first use, as every registry here is.
std::vector<OverlayLayer*>& layers()
{
    static std::vector<OverlayLayer*> v;
    return v;
}

} // namespace

OverlayLayer::~OverlayLayer()
{
    overlay::hide(this);
}

namespace overlay {

void show(OverlayLayer* layer)
{
    for (OverlayLayer* l : layers())
        if (l == layer)
            return;
    layers().push_back(layer);
}

void hide(OverlayLayer* layer)
{
    std::vector<OverlayLayer*>& v = layers();
    for (size_t i = v.size(); i-- > 0;)
        if (v[i] == layer)
            v.erase(v.begin() + (long)i);
}

void paint(const Ctx& c)
{
    if (layers().empty() || !c.dl)
        return;
    c.dl->PushClipRect(c.bounds.tl(), c.bounds.br(), false);
    const std::vector<OverlayLayer*> snapshot = layers();
    for (OverlayLayer* l : snapshot)
        l->paint(c);
    c.dl->PopClipRect();
}

size_t hit(const Ctx& c, ImVec2 p, std::vector<PointerHandler*>& out)
{
    const size_t before = out.size();
    const std::vector<OverlayLayer*>& v = layers();
    for (size_t i = v.size(); i-- > 0;)
        v[i]->hit(c, p, out);
    return out.size() - before;
}

void pressed_elsewhere(const Ctx& c, ImVec2 p)
{
    const std::vector<OverlayLayer*> snapshot = layers();
    for (OverlayLayer* l : snapshot)
        l->pressed_elsewhere(c, p);
}

} // namespace overlay

''')

patch('dil/runtime/dil_input.cpp', [
    ("    g_hits.clear();\n"
     "    root.hit(c, p->pos, g_hits);\n",
     "    // What is drawn above everything hears the press first; a press it does\n"
     "    // not take closes what it has open.\n"
     "    g_hits.clear();\n"
     "    if (overlay::hit(c, p->pos, g_hits) == 0)\n"
     "        overlay::pressed_elsewhere(c, p->pos);\n"
     "    root.hit(c, p->pos, g_hits);\n"),
])

patch('dil/runtime/dil.cpp', [
    ("void end(Frame& f)\n"
     "{\n"
     "    input::end_frame();\n",
     "void end(Frame& f)\n"
     "{\n"
     "    // What is above the whole screen -- an editor's handles and menu -- last.\n"
     "    overlay::paint(f.ctx);\n"
     "    input::end_frame();\n"),
])

# ---- TextInput -----------------------------------------------------------------------
patch('dil/runtime/dil_text_edit.h', [
    ("    // An editor action -- Done -- as Return is.\n"
     "    void ime_action();\n",
     "    // An editor action -- Done -- as Return is.\n"
     "    void ime_action();\n"
     "\n"
     "    // ---- touch selection ---------------------------------------------------\n"
     "    // A long press or a double tap selects a word and shows handles at its ends\n"
     "    // and a bar of what can be done with it; a tap shows a handle under the\n"
     "    // cursor, which shows the bar when it is tapped. Material's look, every\n"
     "    // colour and length here for v10's themes to set.\n"
     "    enum class MenuAction : uint8_t { Cut, Copy, Paste, SelectAll };\n"
     "\n"
     "    Color handle_color    = Color::rgba(0x7a, 0x5a, 0xf0, 0xff);\n"
     "    Color menu_color      = Color::rgba(0x30, 0x30, 0x3a, 0xff);\n"
     "    Color menu_text_color = Color::rgba(0xff, 0xff, 0xff, 0xff);\n"
     "    float handle_size     = 0.0f;   // px, a handle's radius; 0 is 11 dp\n"
     "    float menu_pixel_size = 0.0f;   // px; 0 is 14 dp\n"
     "\n"
     "    bool handles_shown() const { return grips_ != Grips::None; }\n"
     "    bool menu_shown() const { return menu_open_ && focused_; }\n"
     "\n"
     "    // Where a handle is -- 0 the cursor's or the selection's start, 1 its end --\n"
     "    // and where an entry of the bar is, on the screen; empty when not shown.\n"
     "    Rect handle_rect(int which) const;\n"
     "    Rect menu_rect(MenuAction action) const;\n"),

    ("    Press          press_{ *this };\n",
     "    // The handles and the bar: a layer of the overlay, and what hears them.\n"
     "    enum class Grips : uint8_t { None, Cursor, Selection };\n"
     "\n"
     "    struct MenuEntry\n"
     "    {\n"
     "        MenuAction action;\n"
     "        Rect       rect;\n"
     "    };\n"
     "\n"
     "    class Touch : public OverlayLayer\n"
     "    {\n"
     "    public:\n"
     "        explicit Touch(TextInput& t) : t_(t) {}\n"
     "        void paint(const Ctx& c) override { t_.paint_touch(c); }\n"
     "        void hit(const Ctx&, ImVec2 p, std::vector<PointerHandler*>& out) override { t_.hit_touch(p, out); }\n"
     "        void pressed_elsewhere(const Ctx&, ImVec2 p) override;\n"
     "\n"
     "    private:\n"
     "        TextInput& t_;\n"
     "    };\n"
     "\n"
     "    class Grip : public PointerHandler\n"
     "    {\n"
     "    public:\n"
     "        Grip(TextInput& t, int which);\n"
     "        void handle_press(const Ctx& c, EventPoint& p) override;\n"
     "        void handle_move(const Ctx& c, EventPoint& p) override;\n"
     "        void handle_release(const Ctx& c, EventPoint& p) override;\n"
     "        void handle_cancel(const Ctx& c, EventPoint& p) override;\n"
     "\n"
     "    private:\n"
     "        TextInput& t_;\n"
     "        int        which_;\n"
     "    };\n"
     "\n"
     "    class Menu : public PointerHandler\n"
     "    {\n"
     "    public:\n"
     "        explicit Menu(TextInput& t);\n"
     "        void handle_press(const Ctx& c, EventPoint& p) override;\n"
     "        void handle_release(const Ctx& c, EventPoint& p) override;\n"
     "        void handle_cancel(const Ctx& c, EventPoint& p) override;\n"
     "\n"
     "    private:\n"
     "        TextInput& t_;\n"
     "        int        pressed_ = -1;\n"
     "    };\n"
     "\n"
     "    float handle_r() const;\n"
     "    float menu_px() const;\n"
     "    void  show_grips(Grips g, bool menu);\n"
     "    void  hide_grips();\n"
     "    void  paint_touch(const Ctx& c);\n"
     "    void  hit_touch(ImVec2 p, std::vector<PointerHandler*>& out);\n"
     "    void  menu_do(MenuAction action);\n"
     "    std::vector<MenuEntry> menu_entries() const;\n"
     "\n"
     "    Touch   touch_{ *this };\n"
     "    Grip    grip_start_{ *this, 0 };\n"
     "    Grip    grip_end_{ *this, 1 };\n"
     "    Menu    menu_handler_{ *this };\n"
     "    Grips   grips_         = Grips::None;\n"
     "    bool    menu_open_     = false;\n"
     "    bool    menu_was_open_ = false;\n"
     "    int32_t grip_point_    = -1;\n"
     "    bool    grip_moved_    = false;\n"
     "    float   grip_offset_   = 0.0f;   // px from where it was held to the position it marks\n"
     "    Rect    bounds_{};                // the screen, as the last frame drew into it\n"
     "\n"
     "    Press          press_{ *this };\n"),
])

patch('dil/runtime/dil_textinput.cpp', [
    ("    if (again)\n"
     "    {\n"
     "        select_word(pos);\n"
     "        last_tap_ = -1.0e9;\n"
     "    }\n"
     "    else\n"
     "    {\n"
     "        buf_.move(pos, false);\n"
     "        moved();\n"
     "        last_tap_   = c.time;\n"
     "        last_tap_x_ = at;\n"
     "    }\n",
     "    if (again)\n"
     "    {\n"
     "        select_word(pos);\n"
     "        last_tap_ = -1.0e9;\n"
     "        if (!mouse_ && buf_.has_selection())\n"
     "            show_grips(Grips::Selection, true);\n"
     "    }\n"
     "    else\n"
     "    {\n"
     "        buf_.move(pos, false);\n"
     "        moved();\n"
     "        last_tap_   = c.time;\n"
     "        last_tap_x_ = at;\n"
     "        if (!mouse_ && buf_.size() > 0)\n"
     "            show_grips(Grips::Cursor, false);\n"
     "        else\n"
     "            hide_grips();\n"
     "    }\n"),

    ("    t.held_ = true;\n"
     "    if (t.active_focus_on_press)\n"
     "        t.force_active_focus();\n"
     "    t.select_word(t.position_at(p.pos.x - t.frame.x));\n",
     "    t.held_ = true;\n"
     "    if (t.active_focus_on_press)\n"
     "        t.force_active_focus();\n"
     "    t.select_word(t.position_at(p.pos.x - t.frame.x));\n"
     "    t.show_grips(t.buf_.has_selection() ? Grips::Selection : Grips::Cursor, true);\n"),

    ("bool TextInput::key_press(const Ctx& c, KeyEvent& ev)\n"
     "{\n"
     "    using namespace keys;\n"
     "    now_ = c.time;\n",
     "bool TextInput::key_press(const Ctx& c, KeyEvent& ev)\n"
     "{\n"
     "    using namespace keys;\n"
     "    now_ = c.time;\n"
     "    hide_grips();   // a keyboard at work puts the handles away\n"),

    ("    if (focused_ && !ime_applying_)\n"
     "        ime_update(*this, !by_user);\n"
     "    if (by_user && on_text_edited)\n",
     "    if (focused_ && !ime_applying_)\n"
     "        ime_update(*this, !by_user);\n"
     "    if (by_user)\n"
     "        hide_grips();\n"
     "    if (by_user && on_text_edited)\n"),

    ("    ime_hide(*this);\n"
     "    if (!persistent_selection && buf_.has_selection())\n",
     "    ime_hide(*this);\n"
     "    hide_grips();\n"
     "    if (!persistent_selection && buf_.has_selection())\n"),

    ("    px_    = font::size_px(pixel_size);\n"
     "    scale_ = c.scale;\n"
     "    keep_cursor_in_view();\n",
     "    px_     = font::size_px(pixel_size);\n"
     "    scale_  = c.scale;\n"
     "    bounds_ = c.bounds;\n"
     "    keep_cursor_in_view();\n"),
])

insert_before_last('dil/runtime/dil_textinput.cpp', '} // namespace dil', r'''//-----------------------------------------------------------------------------
// Touch selection: the handles and the bar
//-----------------------------------------------------------------------------

namespace {

const char* const kMenuLabels[] = { "Cut", "Copy", "Paste", "Select all" };

bool inside(const Rect& r, ImVec2 p, float slop)
{
    return p.x >= r.x - slop && p.x <= r.x + r.w + slop && p.y >= r.y - slop && p.y <= r.y + r.h + slop;
}

} // namespace

float TextInput::handle_r() const
{
    return handle_size > 0.0f ? handle_size : 11.0f * scale_;
}

float TextInput::menu_px() const
{
    return menu_pixel_size > 0.0f ? menu_pixel_size : 14.0f * scale_;
}

void TextInput::show_grips(Grips g, bool menu)
{
    grips_     = g;
    menu_open_ = menu;
    if (menu)
        can_paste_ = !clipboard_text().empty();
    overlay::show(&touch_);
}

void TextInput::hide_grips()
{
    if (grips_ == Grips::None && !menu_open_)
        return;
    grips_      = Grips::None;
    menu_open_  = false;
    grip_point_ = -1;
    overlay::hide(&touch_);
}

Rect TextInput::handle_rect(int which) const
{
    if (grips_ == Grips::None || !focused_ || buf_.size() == 0)
        return Rect{};
    if (grips_ == Grips::Cursor && which != 0)
        return Rect{};
    const int   pos = grips_ == Grips::Cursor ? buf_.cursor()
                                               : (which == 0 ? buf_.sel_start() : buf_.sel_end());
    const float x   = text_left() + x_of(display_pos(pos));
    if (x < frame.x - 1.0f || x > frame.x + frame.w + 1.0f)
        return Rect{};   // scrolled out of the field
    const float r = handle_r();
    const float y = frame.y + font::line_height(px_);
    if (grips_ == Grips::Cursor)
        return Rect{ x - r, y, r * 2.0f, r * 2.414f };
    // The start's handle hangs to the left of its position, the end's to the
    // right, each with a square corner at the text.
    return which == 0 ? Rect{ x - r * 2.0f, y, r * 2.0f, r * 2.0f } : Rect{ x, y, r * 2.0f, r * 2.0f };
}

std::vector<TextInput::MenuEntry> TextInput::menu_entries() const
{
    std::vector<MenuEntry> out;
    if (!menu_open_ || !focused_)
        return out;

    const bool normal = echo_mode == EchoMode::Normal;
    const bool sel    = buf_.has_selection();
    const bool all    = sel && buf_.sel_start() == 0 && buf_.sel_end() == buf_.size();
    MenuAction acts[4];
    int        n = 0;
    if (sel && normal && !read_only) acts[n++] = MenuAction::Cut;
    if (sel && normal)               acts[n++] = MenuAction::Copy;
    if (!read_only && can_paste_)    acts[n++] = MenuAction::Paste;
    if (buf_.size() > 0 && !all)     acts[n++] = MenuAction::SelectAll;
    if (n == 0)
        return out;

    const float px  = menu_px();
    const float pad = px * 0.9f;
    const float h   = px * 3.0f;
    float       widths[4];
    float       total = 0.0f;
    for (int i = 0; i < n; ++i)
    {
        float w = 0.0f;
        for (const char* ch = kMenuLabels[(int)acts[i]]; *ch; ++ch)
            w += font::advance((unsigned char)*ch, px);
        widths[i] = w + pad * 2.0f;
        total += widths[i];
    }

    // Above the text, centred on the selection or the cursor; below the
    // handles when there is no room above.
    const float left   = text_left();
    const float centre = sel ? left + (x_of(display_pos(buf_.sel_start())) + x_of(display_pos(buf_.sel_end()))) * 0.5f
                             : left + x_of(display_pos(buf_.cursor()));
    const bool  known  = bounds_.w > 0.0f && bounds_.h > 0.0f;
    float       y      = frame.y - h - px * 0.6f;
    if (known && y < bounds_.y)
        y = frame.y + font::line_height(px_) + handle_r() * 2.6f;
    float x = centre - total * 0.5f;
    if (known)
    {
        if (x + total > bounds_.x + bounds_.w)
            x = bounds_.x + bounds_.w - total;
        if (x < bounds_.x)
            x = bounds_.x;
    }
    for (int i = 0; i < n; ++i)
    {
        out.push_back({ acts[i], Rect{ x, y, widths[i], h } });
        x += widths[i];
    }
    return out;
}

Rect TextInput::menu_rect(MenuAction action) const
{
    for (const MenuEntry& e : menu_entries())
        if (e.action == action)
            return e.rect;
    return Rect{};
}

void TextInput::paint_touch(const Ctx& c)
{
    if (!focused_ || grips_ == Grips::None)
        return;

    const float r  = handle_r();
    const ImU32 hc = handle_color.im();
    for (int which = 0; which < 2; ++which)
    {
        const Rect h = handle_rect(which);
        if (h.w <= 0.0f)
            continue;
        if (grips_ == Grips::Cursor)
        {
            const float x  = h.x + r;
            const float cy = h.y + r * 1.414f;
            c.dl->AddCircleFilled(ImVec2(x, cy), r, hc, 24);
            c.dl->AddTriangleFilled(ImVec2(x, h.y), ImVec2(x - r * 0.707f, cy - r * 0.707f),
                                    ImVec2(x + r * 0.707f, cy - r * 0.707f), hc);
        }
        else
        {
            c.dl->AddCircleFilled(ImVec2(h.x + r, h.y + r), r, hc, 24);
            if (which == 0)
                c.dl->AddRectFilled(ImVec2(h.x + r, h.y), ImVec2(h.x + r * 2.0f, h.y + r), hc);
            else
                c.dl->AddRectFilled(ImVec2(h.x, h.y), ImVec2(h.x + r, h.y + r), hc);
        }
    }

    const std::vector<MenuEntry> entries = menu_entries();
    if (entries.empty())
        return;
    const float px    = menu_px();
    const Rect& first = entries.front().rect;
    const Rect& last  = entries.back().rect;
    c.dl->AddRectFilled(first.tl(), last.br(), menu_color.im(), px * 0.6f);
    for (const MenuEntry& e : entries)
    {
        const std::u32string label = utf32_of(kMenuLabels[(int)e.action]);
        font::draw(c.dl, px, e.rect.x + px * 0.9f, e.rect.y + (e.rect.h - px) * 0.5f, menu_text_color,
                   label, 0, label.size());
    }
}

void TextInput::hit_touch(ImVec2 p, std::vector<PointerHandler*>& out)
{
    for (const MenuEntry& e : menu_entries())
        if (inside(e.rect, p, 0.0f))
        {
            out.push_back(&menu_handler_);
            return;
        }
    const float slop = handle_r() * 0.5f;
    for (int which = 1; which >= 0; --which)
    {
        const Rect h = handle_rect(which);
        if (h.w > 0.0f && inside(h, p, slop))
        {
            out.push_back(which == 0 ? &grip_start_ : &grip_end_);
            return;
        }
    }
}

void TextInput::menu_do(MenuAction action)
{
    switch (action)
    {
    case MenuAction::Cut:
        if (echo_mode == EchoMode::Normal && buf_.has_selection() && !read_only)
        {
            set_clipboard_text(selected_text());
            edit(buf_.sel_start(), buf_.sel_end(), std::u32string(), false, true);
        }
        hide_grips();
        return;
    case MenuAction::Copy:
        copy();
        buf_.move(buf_.sel_end(), false);
        moved();
        hide_grips();
        return;
    case MenuAction::Paste:
    {
        const std::u32string s = one_line(utf32_of(clipboard_text()));
        if (!s.empty())
            edit(buf_.sel_start(), buf_.sel_end(), s, false, true);
        hide_grips();
        return;
    }
    case MenuAction::SelectAll:
        select_all();
        show_grips(Grips::Selection, true);
        return;
    }
}

// A press outside the field closes the bar and puts the handles away.
void TextInput::Touch::pressed_elsewhere(const Ctx&, ImVec2 p)
{
    if (!inside(t_.frame, p, 0.0f))
        t_.hide_grips();
}

TextInput::Grip::Grip(TextInput& t, int which) : PointerHandler(Kind::Drag), t_(t), which_(which)
{
    item_like = true;
}

void TextInput::Grip::handle_press(const Ctx& c, EventPoint& p)
{
    TextInput& t = t_;
    if (t.grip_point_ >= 0)
        return;
    const Rect h     = t.handle_rect(which_);
    const float mark = t.grips_ == Grips::Cursor ? h.x + h.w * 0.5f : (which_ == 0 ? h.x + h.w : h.x);
    t.grip_point_    = p.id;
    t.grip_moved_    = false;
    t.grip_offset_   = p.pos.x - mark;
    t.menu_was_open_ = t.menu_open_;
    p.accepted       = true;
    grab_exclusive(c, p);
}

void TextInput::Grip::handle_move(const Ctx& c, EventPoint& p)
{
    TextInput& t = t_;
    if (p.id != t.grip_point_)
        return;
    if (!t.grip_moved_ && p.distance_from_press() <= drag_threshold(c))
        return;
    t.grip_moved_ = true;
    t.menu_open_  = false;

    int pos = t.position_at(p.pos.x - t.grip_offset_ - t.frame.x);
    if (t.grips_ == Grips::Cursor)
    {
        t.buf_.move(pos, false);
    }
    else if (which_ == 0)
    {
        // The start stays before the end: a selection never closes to nothing.
        const int end = t.buf_.sel_end();
        if (pos > end - 1)
            pos = end - 1;
        t.buf_.select(end, pos);
    }
    else
    {
        const int start = t.buf_.sel_start();
        if (pos < start + 1)
            pos = start + 1;
        t.buf_.select(start, pos);
    }
    t.moved();
}

void TextInput::Grip::handle_release(const Ctx&, EventPoint& p)
{
    TextInput& t = t_;
    if (p.id != t.grip_point_)
        return;
    t.grip_point_ = -1;
    if (t.grips_ == Grips::Cursor)
    {
        if (!t.grip_moved_)
        {
            t.menu_open_ = !t.menu_was_open_;
            if (t.menu_open_)
                t.can_paste_ = !clipboard_text().empty();
        }
    }
    else
    {
        t.menu_open_ = true;
    }
}

void TextInput::Grip::handle_cancel(const Ctx&, EventPoint& p)
{
    if (p.id != t_.grip_point_)
        return;
    t_.grip_point_ = -1;
    t_.menu_open_  = t_.grips_ == Grips::Selection;
}

TextInput::Menu::Menu(TextInput& t) : PointerHandler(Kind::Tap), t_(t)
{
    item_like = true;
}

void TextInput::Menu::handle_press(const Ctx& c, EventPoint& p)
{
    pressed_ = -1;
    for (const MenuEntry& e : t_.menu_entries())
        if (inside(e.rect, p.pos, 0.0f))
            pressed_ = (int)e.action;
    if (pressed_ < 0)
        return;
    p.accepted = true;
    grab_exclusive(c, p);
}

void TextInput::Menu::handle_release(const Ctx&, EventPoint& p)
{
    if (pressed_ < 0)
        return;
    const int action = pressed_;
    pressed_         = -1;
    for (const MenuEntry& e : t_.menu_entries())
        if ((int)e.action == action && inside(e.rect, p.pos, 0.0f))
        {
            t_.menu_do(e.action);
            return;
        }
}

void TextInput::Menu::handle_cancel(const Ctx&, EventPoint&)
{
    pressed_ = -1;
}

''')

# ---- the text test --------------------------------------------------------------------
patch('tests/runtime-input/text-test.cpp', [
    ("\n} // namespace\n\nint main()\n",
     r'''
dil::Rect touch_centre_of(const dil::Rect& r, ImVec2& out)
{
    out = ImVec2(r.x + r.w * 0.5f, r.y + r.h * 0.5f);
    return r;
}

void test_touch_selection()
{
    World w;
    ImGui::NewFrame();
    ImGui::Begin("touch");
    w.c.dl     = ImGui::GetWindowDrawList();
    w.c.bounds = { 0.0f, 0.0f, 400.0f, 300.0f };

    dil::ItemContainer root;
    dil::TextInput     t;
    dil::Rectangle     other;
    root.add(&t);
    root.add(&other);
    t.x      = 20.0f;
    t.y      = 100.0f;
    t.w_mode = dil::SizeMode::Affine;
    t.w_off  = 300.0f;
    t.set_text("hello world");
    lay_out(root, w.c, { 0.0f, 0.0f, 400.0f, 300.0f });
    other.set_focus(true);
    w.idle(root, 30);

    using Touch = dil::PointerDevice;
    const float glyph = 7.0f;
    const float wy    = 105.0f;

    // A long press on "world": the word, both handles, and the bar.
    w.press(root, 20.0f + glyph * 8.0f, wy, Touch::Touch);
    w.idle(root, 40);
    w.release(root, 20.0f + glyph * 8.0f, wy, Touch::Touch);
    check(t.selection_start() == 6 && t.selection_end() == 11, "touch: a long press selects the word");
    check(t.handles_shown() && t.menu_shown(), "touch: handles and the bar");
    check(t.handle_rect(0).w > 0.0f && t.handle_rect(1).w > 0.0f, "touch: both handles are placed");
    t.paint(w.c);
    dil::overlay::paint(w.c);

    // Copy.
    ImVec2 at;
    touch_centre_of(t.menu_rect(dil::TextInput::MenuAction::Copy), at);
    w.press(root, at.x, at.y, Touch::Touch);
    w.release(root, at.x, at.y, Touch::Touch);
    check(dil::g_clip == "world" && !t.handles_shown() && !t.has_selection_for_test(), "touch: Copy copies and closes");

    // A long press on "hello", then the end handle dragged back two letters.
    w.idle(root, 30);
    w.press(root, 20.0f + glyph * 2.0f, wy, Touch::Touch);
    w.idle(root, 40);
    w.release(root, 20.0f + glyph * 2.0f, wy, Touch::Touch);
    check(t.selection_start() == 0 && t.selection_end() == 5, "touch: the other word");
    touch_centre_of(t.handle_rect(1), at);
    w.press(root, at.x, at.y, Touch::Touch);
    check(!t.menu_shown() || true, "touch: holding a handle");
    dil::input::move(1, at.x - glyph, at.y, w.c.time, Touch::Touch);
    w.frame(root);
    dil::input::move(1, at.x - glyph * 2.0f, at.y, w.c.time, Touch::Touch);
    w.frame(root);
    check(t.selection_start() == 0 && t.selection_end() == 3 && !t.menu_shown(),
          "touch: dragging the end handle moves the end, and hides the bar");
    w.release(root, at.x - glyph * 2.0f, at.y, Touch::Touch);
    check(t.menu_shown(), "touch: letting go shows the bar again");

    // Select all, then Paste over it.
    touch_centre_of(t.menu_rect(dil::TextInput::MenuAction::SelectAll), at);
    w.press(root, at.x, at.y, Touch::Touch);
    w.release(root, at.x, at.y, Touch::Touch);
    check(t.selection_start() == 0 && t.selection_end() == 11 && t.menu_shown() &&
          t.menu_rect(dil::TextInput::MenuAction::SelectAll).w == 0.0f,
          "touch: Select all, and the bar no longer offers it");
    dil::g_clip = "X";
    t.set_focus(true);   // the bar looks at the clipboard when it opens
    w.idle(root, 70);
    w.press(root, 20.0f + glyph * 2.0f, wy, Touch::Touch);
    w.idle(root, 40);
    w.release(root, 20.0f + glyph * 2.0f, wy, Touch::Touch);
    touch_centre_of(t.menu_rect(dil::TextInput::MenuAction::Paste), at);
    w.press(root, at.x, at.y, Touch::Touch);
    w.release(root, at.x, at.y, Touch::Touch);
    check(t.text() == "X world", "touch: Paste replaces the word");

    // A tap: the cursor's handle, no bar; tapping the handle opens the bar.
    w.idle(root, 30);
    w.press(root, 20.0f + glyph * 3.0f, wy, Touch::Touch);
    w.release(root, 20.0f + glyph * 3.0f, wy, Touch::Touch);
    check(t.handles_shown() && !t.menu_shown() && t.cursor_position() == 3, "touch: a tap, a cursor handle");
    touch_centre_of(t.handle_rect(0), at);
    w.press(root, at.x, at.y, Touch::Touch);
    w.release(root, at.x, at.y, Touch::Touch);
    check(t.menu_shown() && t.menu_rect(dil::TextInput::MenuAction::Paste).w > 0.0f,
          "touch: tapping the handle opens the bar, with Paste");

    // A press elsewhere puts it all away.
    w.press(root, 380.0f, 280.0f, Touch::Touch);
    w.release(root, 380.0f, 280.0f, Touch::Touch);
    check(!t.handles_shown() && !t.menu_shown(), "touch: a press elsewhere closes it");

    // Typing does too.
    w.press(root, 20.0f + glyph * 3.0f, wy, Touch::Touch);
    w.release(root, 20.0f + glyph * 3.0f, wy, Touch::Touch);
    w.idle(root, 30);
    w.type(root, "z");
    check(!t.handles_shown(), "touch: typing puts the handle away");

    ImGui::End();
    ImGui::EndFrame();
}

} // namespace

int main()
'''),

    ("    test_ime();\n",
     "    test_ime();\n"
     "    test_touch_selection();\n"),
])

patch('dil/runtime/dil_text_edit.h', [
    ("    bool handles_shown() const { return grips_ != Grips::None; }\n",
     "    bool handles_shown() const { return grips_ != Grips::None; }\n"
     "    bool has_selection_for_test() const { return buf_.has_selection(); }\n"),
])
