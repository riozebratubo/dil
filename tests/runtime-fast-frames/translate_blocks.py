# One-off edit (2026-10-20): translate blocks in dil.cpp's fast frames. A
# target moved by a translation (field 8: a StackView page sliding) is drawn
# through a recording, placed with DrawList::replay_fixed(); a fast frame moves
# it in place with move_replayed() by how far its x and y moved. Native fast
# animations name their targets each full frame and move them after each
# fast-frame step. Run once from the repo root.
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


edit('dil/runtime/dil.cpp', [
    # FastMark: a translate flag; the forward declaration of its end.
    ('''    bool       full_alpha = false;   // drawn at its own opacity 1; fast_block_end() fades it
};''', '''    bool       full_alpha = false;   // drawn at its own opacity 1; fast_block_end() fades it
    bool       translate  = false;   // drawn through a recording a fast frame moves (fast_translate_end())
    RecordMark rec_mark;
    Vec2       origin;
};'''),
    ('''static void     fast_block_end(const Item& it, DrawList& dl, const FastMark& m);''',
     '''static void     fast_block_end(const Item& it, DrawList& dl, const FastMark& m);
static bool     fast_translate_end(const Item& it, DrawList& dl, const FastMark& m);
static void     fast_translate_begin(DrawList& dl, FastMark& m, Vec2 origin);'''),

    # render(): the translate path around the paint.
    ('''    if (!paint_cache && c.dl && !layered)
        paint_cache_adopt(*this, c);
    if (paint_cache && c.dl && !layered)
        paint_through_cache(c);
    else
    {
        if (paint_watch_)
            paint_note_watch(*this);
        paint(c);
    }''', '''    // A target a fast animation translates (a page sliding): drawn through
    // a recording, which the fast frames that follow move in place.
    if (fast_mark.translate)
    {
        fast_translate_begin(*c.dl, fast_mark,
                             Vec2(frame.x + c.dl->transform().tx, frame.y + c.dl->transform().ty));
        if (paint_cache)
            paint_through_cache(c);
        else
        {
            if (paint_watch_)
                paint_note_watch(*this);
            paint(c);
        }
        if (!fast_translate_end(*this, *c.dl, fast_mark))
        {
            // It drew what a recording cannot carry: drawn the ordinary way.
            if (paint_watch_)
                paint_note_watch(*this);
            paint(c);
        }
    }
    else
    {
        if (!paint_cache && c.dl && !layered)
            paint_cache_adopt(*this, c);
        if (paint_cache && c.dl && !layered)
            paint_through_cache(c);
        else
        {
            if (paint_watch_)
                paint_note_watch(*this);
            paint(c);
        }
    }'''),
    ('''    if (fast_mark.b)
        fast_block_end(*this, *c.dl, fast_mark);''', '''    if (fast_mark.b && !fast_mark.translate)
        fast_block_end(*this, *c.dl, fast_mark);'''),

    # FastBlock: what a translate block keeps.
    ('''    float   opacity = 1.0f;     // its own, as it was drawn
    std::vector<DrawVert> verts;   // what it drew, as it drew it
};''', '''    float   opacity = 1.0f;     // its own, as it was drawn
    std::vector<DrawVert> verts;   // what it drew, as it drew it

    // A translate block: its recording, where it was replayed, the origin it
    // was drawn at and is at now, its x and y then (px), and its extent.
    bool                 translate = false;
    DrawRecording        rec;
    DrawList::ReplaySpan span;
    Vec2                 origin, at;
    float                px0 = 0.0f, py0 = 0.0f;
    ClipRect             ext;
};'''),

    # fast_frame_begin: native animations name their targets.
    ('''    s.noting = true;
    for (Animation* a : s.anims)
    {
        if (!a->running())
            continue;
        for (Item* it : a->fast_items())''', '''    s.noting = true;
    for (Animation* a : s.anims)
    {
        if (!a->running())
            continue;
        a->refresh_fast_items();   // a native one names what it moves now
        for (Item* it : a->fast_items())'''),

    # fast_block_begin: translate blocks.
    ('''    b->parent = dl.transform();
    b->clip   = dl.clip();
    b->v0     = dl.vertex_count();
    m.b       = b;''', '''    b->parent    = dl.transform();
    b->clip      = dl.clip();
    b->v0        = dl.vertex_count();
    b->translate = false;
    // Translated: only that, with nothing turning or scaling it -- a
    // recording only ever moves. Anything else with it is not done here.
    if (b->fields & 8)
    {
        if (b->fields != 8 || !dl.transform_translation_only() || it.transformed())
            return m;
        m.translate = true;
    }
    m.b       = b;'''),

    # fast_frame: precheck for native ones; their step hook; translate patches.
    ('''        if (a->paused())
            continue;
        any = true;
        for (const Item* it : a->fast_items())''', '''        if (a->paused())
            continue;
        if (a->fast_native() && a->fast_items().empty())
            return fast_refuse();   // nothing it can move this way now
        any = true;
        for (const Item* it : a->fast_items())'''),
    ('''    for (Animation* a : s.anims)
        if (a->running() && !a->paused())
            s.ops->tick(a, dt);
    s.in = false;''', '''    for (Animation* a : s.anims)
        if (a->running() && !a->paused())
        {
            s.ops->tick(a, dt);
            a->fast_apply();   // a native one moves what it names
        }
    s.in = false;'''),
    ('''    for (const Item* it : s.touched)
    {
        const FastBlock* b = fast_block(it);
        // Not drawn last frame -- what holds it did not draw it -- so nothing
        // on the screen moves.
        if (!b || !b->drawn || !b->ok || b->outside)
            continue;
        seen = true;''', '''    for (const Item* it : s.touched)
    {
        FastBlock* b = fast_block(it);
        // Not drawn last frame -- what holds it did not draw it -- so nothing
        // on the screen moves.
        if (!b || !b->drawn || !b->ok || b->outside)
            continue;
        seen = true;
        if (b->translate)
        {
            // Moved by how far its x and y have, to whole pixels (no glyph
            // lands between two), its recording placed there in the list.
            const Vec2 to(b->origin.x + roundf(it->x - b->px0), b->origin.y + roundf(it->y - b->py0));
            if (to.x == b->at.x && to.y == b->at.y)
                continue;
            ClipRect r{ fminf(b->at.x, to.x) + b->ext.x0 - 1.0f, fminf(b->at.y, to.y) + b->ext.y0 - 1.0f,
                        fmaxf(b->at.x, to.x) + b->ext.x1 + 1.0f, fmaxf(b->at.y, to.y) + b->ext.y1 + 1.0f };
            draw_list().move_replayed(b->rec, b->span, to);
            b->at = to;
            const Rect d = display();
            r.x0 = fmaxf(r.x0, fmaxf(b->clip.x0, d.x));
            r.y0 = fmaxf(r.y0, fmaxf(b->clip.y0, d.y));
            r.x1 = fminf(r.x1, fminf(b->clip.x1, d.x + d.w));
            r.y1 = fminf(r.y1, fminf(b->clip.y1, d.y + d.h));
            if (!r.empty())
            {
                if (s.damage.empty())
                    s.damage = r;
                else
                {
                    s.damage.x0 = fminf(s.damage.x0, r.x0);
                    s.damage.y0 = fminf(s.damage.y0, r.y0);
                    s.damage.x1 = fmaxf(s.damage.x1, r.x1);
                    s.damage.y1 = fmaxf(s.damage.y1, r.y1);
                }
            }
            continue;
        }'''),
])

# The translate begin/end, after fast_block_end().
edit('dil/runtime/dil.cpp', [(
    '''bool fast_frame(float dt)
{
    FastState& s = fast_state();''', '''// A translate block's drawing goes into a recording. While it is made, what
// is under it is "inside a recording" (recording()): a paint cache there is
// not culled, and a target inside it is not a block of its own.
static WatchList g_translate_watch;

static void fast_translate_begin(DrawList& dl, FastMark& m, Vec2 origin)
{
    m.origin   = origin;
    m.rec_mark = dl.record_begin();
    g_translate_watch.clear();
    recording().push_back(&g_translate_watch);
}

static bool fast_translate_end(const Item& it, DrawList& dl, const FastMark& m)
{
    FastState& s = fast_state();
    recording().pop_back();
    if (!s.open.empty())
        s.open.pop_back();
    FastBlock& b = *m.b;
    if (!dl.record_end(m.rec_mark, m.origin, b.rec))
        return false;   // the list is as it was; the caller paints it
    PaintCacheOps::note_watch_list(g_translate_watch);
    b.span      = dl.replay_fixed(b.rec, m.origin);
    b.v1        = dl.vertex_count();
    b.origin    = m.origin;
    b.at        = m.origin;
    b.px0       = it.x;
    b.py0       = it.y;
    b.ext       = extent(b.rec);
    b.translate = true;
    b.ok        = !b.poisoned;
    return true;
}

bool fast_frame(float dt)
{
    FastState& s = fast_state();''')])
print('done')
