# One-off edit (2026-10-20): a fast frame says what it changed
# (dil::fast_frame_damage()), and the hosts hand that to
# DamageTracker::known() instead of hashing the whole list. Run once from the
# repo root.
import sys


def edit(p, pairs):
    s = open(p, encoding='utf-8', newline='').read()
    nl = '\r\n' if '\r\n' in s else '\n'
    for old, new in pairs:
        old = old.replace('\n', nl)
        new = new.replace('\n', nl)
        if s.count(old) != 1:
            sys.exit('%s: expected one of: %s' % (p, old[:80]))
        s = s.replace(old, new)
    open(p, 'w', encoding='utf-8', newline='').write(s)


edit('dil/runtime/dil.h', [(
    '''bool fast_frame(float dt);
bool in_fast_frame();''',
    '''bool fast_frame(float dt);
bool in_fast_frame();

// What the last fast frame changed on the screen, in framebuffer px: the old
// and new bounds of what it rewrote, cut to their clips. Empty when nothing
// on the screen moved. For DamageTracker::known(), so a fast frame does not
// hash the whole list to find it.
ClipRect fast_frame_damage();''')])

edit('dil/runtime/dil.cpp', [
    ('''    Mat2D   parent;             // the transform in force around it, its own aside''',
     '''    ClipRect clip;              // the clip it was drawn under
    Mat2D   parent;             // the transform in force around it, its own aside'''),
    ('''    std::vector<Item*>              touched;   // what this fast frame's writers moved''',
     '''    std::vector<Item*>              touched;   // what this fast frame's writers moved
    ClipRect                        damage;    // what it changed on the screen'''),
    ('''    b->parent = dl.transform();
    b->v0     = dl.vertex_count();''',
     '''    b->parent = dl.transform();
    b->clip   = dl.clip();
    b->v0     = dl.vertex_count();'''),
    ('''bool fast_frame(float dt)
{
    FastState& s = fast_state();''',
     '''ClipRect fast_frame_damage() { return fast_state().damage; }

bool fast_frame(float dt)
{
    FastState& s = fast_state();
    s.damage     = ClipRect{};'''),
    ('''        const bool  turn = !move.identity();
        const bool  fade = k != 1.0f;
        for (size_t i = 0; i < b->verts.size(); ++i)
        {
            DrawVert v = b->verts[i];
            if (turn)
                v.pos = move.map(v.pos);
            if (fade)
                v.col = fast_fade(v.col, k);
            out[b->v0 + i] = v;
        }''',
     '''        const bool  turn = !move.identity();
        const bool  fade = k != 1.0f;
        // The damage: where it was drawn and where it is drawn now, a pixel
        // over for the fringe, inside its clip and the display.
        ClipRect was{ 1e30f, 1e30f, -1e30f, -1e30f }, now_at = was;
        auto grow = [](ClipRect& r, Vec2 p) {
            r.x0 = p.x < r.x0 ? p.x : r.x0;
            r.y0 = p.y < r.y0 ? p.y : r.y0;
            r.x1 = p.x > r.x1 ? p.x : r.x1;
            r.y1 = p.y > r.y1 ? p.y : r.y1;
        };
        for (size_t i = 0; i < b->verts.size(); ++i)
        {
            DrawVert v = b->verts[i];
            if (turn)
                v.pos = move.map(v.pos);
            if (fade)
                v.col = fast_fade(v.col, k);
            grow(was, out[b->v0 + i].pos);
            grow(now_at, v.pos);
            out[b->v0 + i] = v;
        }
        if (b->verts.empty())
            continue;
        const Rect d = display();
        ClipRect   r{ fminf(was.x0, now_at.x0) - 1.0f, fminf(was.y0, now_at.y0) - 1.0f,
                      fmaxf(was.x1, now_at.x1) + 1.0f, fmaxf(was.y1, now_at.y1) + 1.0f };
        r.x0 = fmaxf(r.x0, fmaxf(b->clip.x0, d.x));
        r.y0 = fmaxf(r.y0, fmaxf(b->clip.y0, d.y));
        r.x1 = fminf(r.x1, fminf(b->clip.x1, d.x + d.w));
        r.y1 = fminf(r.y1, fminf(b->clip.y1, d.y + d.h));
        if (r.empty())
            continue;
        if (s.damage.empty())
            s.damage = r;
        else
        {
            s.damage.x0 = fminf(s.damage.x0, r.x0);
            s.damage.y0 = fminf(s.damage.y0, r.y0);
            s.damage.x1 = fmaxf(s.damage.x1, r.x1);
            s.damage.y1 = fmaxf(s.damage.y1, r.y1);
        }'''),
])

# Windows: a fast frame's damage is known.
edit('dil/app/dil_app_win32.cpp', [(
    '''    const dil::ClipRect changed = damage.frame(dil::draw_list(), fb_w, fb_h, bg, all);''',
    '''    const dil::ClipRect changed = fast ? damage.known(dil::fast_frame_damage(), all)
                                       : damage.frame(dil::draw_list(), fb_w, fb_h, bg, all);''')])

# Android.
edit('dil/app/dil_app_android.cpp', [(
    '''    const dil::ClipRect changed = damage.frame(dil::draw_list(), fb_w, fb_h, key, all);''',
    '''    // A fast frame knows what it changed; a full one hashes the list to find it.
    const dil::ClipRect changed = fast ? damage.known(dil::fast_frame_damage(), all)
                                       : damage.frame(dil::draw_list(), fb_w, fb_h, key, all);''')])

# Linux.
edit('dil/app/dil_app_linux.cpp', [(
    '''    const dil::ClipRect       changed = damage.frame(dil::draw_list(), fb_w, fb_h, bg, all);''',
    '''    const dil::ClipRect       changed = fast ? damage.known(dil::fast_frame_damage(), all)
                                             : damage.frame(dil::draw_list(), fb_w, fb_h, bg, all);''')])
print('done')
