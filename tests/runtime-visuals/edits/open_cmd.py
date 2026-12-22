import sys
sys.path.insert(0, 'tests/runtime-visuals')
from patch import edit

edit('dil/render/dil_draw.cpp',
'''void DrawList::open_cmd()
{
    if (cmds_.empty())
        cmds_.push_back(DrawCmd{ clip_stack_.empty() ? ClipRect{} : clip_stack_.back(),
                                 tex_stack_.empty() ? 0 : tex_stack_.back(), 0, 0 });

    const ClipRect  c = clip_stack_.empty() ? ClipRect{} : clip_stack_.back();
    const TextureId t = tex_stack_.empty() ? 0 : tex_stack_.back();

    DrawCmd& b = cmds_.back();
    if (b.elem_count == 0)
    {
        // Nothing has been written into it yet, so it can simply become the
        // command that is wanted. This is also what makes a push/pop pair with
        // no drawing between it cost nothing.
        b.clip       = c;
        b.tex        = t;
        b.idx_offset = (uint32_t)idx_.size();
        return;
    }
    if (same_clip(b.clip, c) && b.tex == t)
        return;

    cmds_.push_back(DrawCmd{ c, t, (uint32_t)idx_.size(), 0 });
}''',
'''void DrawList::open_cmd()
{
    const ClipRect  c = clip_stack_.empty() ? ClipRect{} : clip_stack_.back();
    const TextureId t = tex_stack_.empty() ? 0 : tex_stack_.back();
    const int       p = pass_stack_.empty() ? 0 : pass_stack_.back();

    auto fresh = [&]() {
        DrawCmd n;
        n.clip       = c;
        n.tex        = t;
        n.pass       = p;
        n.idx_offset = (uint32_t)idx_.size();
        cmds_.push_back(n);
    };

    if (cmds_.empty())
    {
        fresh();
        return;
    }

    DrawCmd& b = cmds_.back();
    if (b.elem_count == 0 && b.tex_pass < 0)
    {
        // Nothing has been written into it yet, so it can simply become the
        // command that is wanted. This is also what makes a push/pop pair with
        // no drawing between it cost nothing. Not a command that draws a layer
        // back: that one has its texture and its effect and is not to be
        // repurposed, however empty it looks before its quad is written.
        b.clip       = c;
        b.tex        = t;
        b.pass       = p;
        b.idx_offset = (uint32_t)idx_.size();
        return;
    }
    if (b.tex_pass < 0 && !b.effect.any() && same_clip(b.clip, c) &&
        b.tex == t && b.pass == p)
        return;

    fresh();
}''')

print('ok')
