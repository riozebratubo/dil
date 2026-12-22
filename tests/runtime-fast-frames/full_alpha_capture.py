# One-off edit (2026-10-20): a target whose opacity a fast animation moves is
# drawn at its own opacity 1 and faded afterwards, so the copy a fast frame
# rewrites it from keeps the colours' full precision -- a ripple fades in
# from 0.1, which an 8-bit copy at 0.1 cannot do -- and the 0.25 floor goes.
# Run once from the repo root.
import sys

p = 'dil/runtime/dil.cpp'
s = open(p, encoding='utf-8', newline='').read()
nl = '\r\n' if '\r\n' in s else '\n'


def rep(old, new):
    global s
    old = old.replace('\n', nl)
    new = new.replace('\n', nl)
    if s.count(old) != 1:
        sys.exit('expected one of: ' + old[:80])
    s = s.replace(old, new)


rep('''struct FastMark
{
    FastBlock* b      = nullptr;
    size_t     cmds   = 0;
    size_t     passes = 0;
    ClipRect   clip;
};''', '''struct FastMark
{
    FastBlock* b          = nullptr;
    size_t     cmds       = 0;
    size_t     passes     = 0;
    ClipRect   clip;
    bool       full_alpha = false;   // drawn at its own opacity 1; fast_block_end() fades it
};''')
rep('''static void     fast_block_end(const Item& it, const DrawList& dl, const FastMark& m);''',
    '''static void     fast_block_end(const Item& it, DrawList& dl, const FastMark& m);''')
rep('''    if (fade)
        c.dl->push_opacity(opacity);''', '''    // A target a fast animation fades is drawn at its own opacity 1, and
    // faded once drawn (fast_block_end()).
    const bool fade_now = fade && !fast_mark.full_alpha;
    if (fade_now)
        c.dl->push_opacity(opacity);''')
rep('''    if (fade)
        c.dl->pop_opacity();''', '''    if (fade_now)
        c.dl->pop_opacity();''')
rep('''    m.clip    = dl.clip();
    s.open.push_back(b);
    return m;
}''', '''    m.clip    = dl.clip();
    // Faded by a fast animation: its copy is taken at its own opacity 1.
    m.full_alpha = (b->fields & 2) != 0;
    s.open.push_back(b);
    return m;
}''')
rep('''static void fast_block_end(const Item& it, const DrawList& dl, const FastMark& m)
{
    if (!m.b)
        return;
    FastState& s = fast_state();
    if (!s.open.empty())
        s.open.pop_back();
    FastBlock& b = *m.b;
    b.v1 = dl.vertex_count();
    if (b.poisoned)
        return;''', '''static void fast_block_end(const Item& it, DrawList& dl, const FastMark& m)
{
    if (!m.b)
        return;
    FastState& s = fast_state();
    if (!s.open.empty())
        s.open.pop_back();
    FastBlock& b = *m.b;
    b.v1 = dl.vertex_count();

    // Drawn at its own opacity 1 (render()): the copy keeps that, and the
    // list gets its opacity now -- what push_opacity() would have given it,
    // to a level.
    std::vector<DrawVert> full;
    if (m.full_alpha)
    {
        DrawVert* const out = dl.vertex_data();
        full.assign(out + b.v0, out + b.v1);
        if (it.opacity < 1.0f)
            for (size_t i = b.v0; i < b.v1; ++i)
                out[i].col = fast_fade(out[i].col, it.opacity);
    }

    if (b.poisoned)
        return;''')
rep('''    b.opacity = it.opacity;
    // Colours drawn faint are too coarse to fade back up from.
    if ((b.fields & 2) && b.opacity < 0.25f)
        return;
    b.verts.assign(dl.vertices().begin() + (std::ptrdiff_t)b.v0, dl.vertices().begin() + (std::ptrdiff_t)b.v1);
    b.ok = true;''', '''    if (m.full_alpha)
    {
        b.opacity = 1.0f;   // what the copy was drawn at
        b.verts.swap(full);
    }
    else
    {
        b.opacity = it.opacity;
        b.verts.assign(dl.vertices().begin() + (std::ptrdiff_t)b.v0, dl.vertices().begin() + (std::ptrdiff_t)b.v1);
    }
    b.ok = true;''')
open(p, 'w', encoding='utf-8', newline='').write(s)
print('done')
