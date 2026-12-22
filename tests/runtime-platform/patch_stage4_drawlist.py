import re
p='dil/render/dil_draw.h'
s=open(p,encoding='utf-8').read()
anchor="//-----------------------------------------------------------------------------\n// The draw list\n//-----------------------------------------------------------------------------\n"
assert anchor in s
add='''//-----------------------------------------------------------------------------
// Recordings (v11 stage 4)
//-----------------------------------------------------------------------------

// What a subtree painted, kept to be drawn again without painting it: its
// vertices relative to the subtree's top-left, its indices from 0, and its
// commands as runs. A run's clip is the subtree's own -- one an item inside it
// pushed -- relative to the same corner, or the clip in force wherever the
// recording is drawn when `own_clip` is false. See DrawList::record_begin().
struct DrawRecording
{
    struct Run
    {
        ClipRect  clip;
        bool      own_clip = false;
        TextureId tex      = 0;
        uint32_t  count    = 0;
    };

    std::vector<DrawVert> vtx;
    std::vector<DrawIdx>  idx;
    std::vector<Run>      runs;

    size_t bytes() const
    {
        return vtx.capacity() * sizeof(DrawVert) + idx.capacity() * sizeof(DrawIdx) +
               runs.capacity() * sizeof(Run);
    }
};

// Where a recording began, so the list can be put back as it was.
struct RecordMark
{
    size_t  vtx = 0, idx = 0, cmds = 0, passes = 0, shaders = 0;
    DrawCmd last;
};

'''
s=s.replace(anchor, add+anchor,1)
old="    bool transform_flat() const { return xf_flat_; }\n"
assert old in s
s=s.replace(old, old+'''
    // Nothing but a translation in force: what a recording can be drawn under,
    // since it only ever moves.
    bool transform_translation_only() const
    {
        return xf_.a == 1.0f && xf_.b == 0.0f && xf_.c == 0.0f && xf_.d == 1.0f;
    }

    //-- recording (v11 stage 4) ---------------------------------------------
    //
    // What is painted between record_begin() and record_end() is taken out of
    // the list into `out`, relative to `origin` -- the subtree's top-left in
    // the coordinates being drawn in -- and the list is put back as it was;
    // replay() then draws it, now or in a later frame, wherever the subtree
    // has moved to. While recording, the clip in force is lifted, so that the
    // recording holds everything and only the subtree's own clips; replay()
    // puts the clip in force at the time back on top. False, with nothing
    // kept, when what was painted cannot be replayed: a layer or a shader.
    RecordMark record_begin();
    bool       record_end(const RecordMark& m, Vec2 origin, DrawRecording& out);
    void       replay(const DrawRecording& r, Vec2 origin);
''',1)
open(p,'w',encoding='utf-8').write(s)

p='dil/render/dil_draw.cpp'
s=open(p,encoding='utf-8').read()
old="void DrawList::prim_reserve(size_t idx_count, size_t vtx_count)\n"
assert old in s
add='''//-----------------------------------------------------------------------------
// Recordings
//-----------------------------------------------------------------------------

namespace {

// The clip a recording is painted under: nothing a screen draws reaches it.
constexpr float kOpen = 1.0e9f;

bool open_clip(const ClipRect& c)
{
    return c.x0 <= -kOpen && c.y0 <= -kOpen && c.x1 >= kOpen && c.y1 >= kOpen;
}

} // namespace

RecordMark DrawList::record_begin()
{
    close_cmd();
    RecordMark m;
    m.vtx     = vtx_.size();
    m.idx     = idx_.size();
    m.cmds    = cmds_.size();
    m.passes  = passes_.size();
    m.shaders = shaders_.size();
    m.last    = cmds_.back();
    push_clip(ClipRect{ -kOpen, -kOpen, kOpen, kOpen }, false);
    return m;
}

bool DrawList::record_end(const RecordMark& m, Vec2 origin, DrawRecording& out)
{
    pop_clip();
    close_cmd();

    // A layer or a shader is a pass of its own, which a recording does not
    // carry: the caller paints the subtree again, the ordinary way.
    bool ok = passes_.size() == m.passes && shaders_.size() == m.shaders;

    out.vtx.clear();
    out.idx.clear();
    out.runs.clear();
    if (ok)
    {
        for (size_t k = m.cmds - 1; k < cmds_.size() && ok; ++k)
        {
            const DrawCmd& d = cmds_[k];
            const size_t from = d.idx_offset > m.idx ? d.idx_offset : m.idx;
            const size_t to   = (size_t)d.idx_offset + d.elem_count;
            if (to <= from)
                continue;
            if (d.tex_pass >= 0 || d.effect.any() || d.pass != m.last.pass)
            {
                ok = false;
                break;
            }
            DrawRecording::Run r;
            r.own_clip = !open_clip(d.clip);
            r.clip     = r.own_clip ? ClipRect{ d.clip.x0 - origin.x, d.clip.y0 - origin.y,
                                                d.clip.x1 - origin.x, d.clip.y1 - origin.y }
                                    : ClipRect{};
            r.tex   = d.tex;
            r.count = (uint32_t)(to - from);
            out.runs.push_back(r);
            for (size_t i = from; i < to; ++i)
            {
                if (idx_[i] < m.vtx)
                {
                    ok = false;   // shares a vertex written before: not ours to take
                    break;
                }
                out.idx.push_back((DrawIdx)(idx_[i] - m.vtx));
            }
        }
    }
    if (ok)
    {
        out.vtx.assign(vtx_.begin() + (std::ptrdiff_t)m.vtx, vtx_.end());
        for (DrawVert& v : out.vtx)
        {
            v.pos.x -= origin.x;
            v.pos.y -= origin.y;
        }
    }
    else
    {
        out.vtx.clear();
        out.idx.clear();
        out.runs.clear();
    }

    // As it was before the recording began.
    vtx_.resize(m.vtx);
    idx_.resize(m.idx);
    cmds_.resize(m.cmds);
    cmds_.back() = m.last;
    passes_.resize(m.passes);
    shaders_.resize(m.shaders);
    return ok;
}

void DrawList::replay(const DrawRecording& r, Vec2 origin)
{
    if (r.runs.empty())
        return;
    const DrawIdx base = (DrawIdx)vtx_.size();
    vtx_.reserve(vtx_.size() + r.vtx.size());
    for (const DrawVert& v : r.vtx)
        vtx_.push_back(DrawVert{ Vec2(v.pos.x + origin.x, v.pos.y + origin.y), v.uv, v.col });

    const ClipRect around = clip();
    size_t at = 0;
    for (const DrawRecording::Run& run : r.runs)
    {
        ClipRect c = around;
        if (run.own_clip)
        {
            c.x0 = fmaxf(c.x0, run.clip.x0 + origin.x);
            c.y0 = fmaxf(c.y0, run.clip.y0 + origin.y);
            c.x1 = fminf(c.x1, run.clip.x1 + origin.x);
            c.y1 = fminf(c.y1, run.clip.y1 + origin.y);
        }
        if (!c.empty())
        {
            clip_stack_.push_back(c);
            tex_stack_.push_back(run.tex);
            open_cmd();
            idx_.reserve(idx_.size() + run.count);
            for (uint32_t i = 0; i < run.count; ++i)
                idx_.push_back(r.idx[at + i] + base);
            close_cmd();
            tex_stack_.pop_back();
            clip_stack_.pop_back();
        }
        at += run.count;
    }
}

'''
s=s.replace(old, add+old,1)
open(p,'w',encoding='utf-8').write(s)
