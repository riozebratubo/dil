import sys
sys.path.insert(0, 'tests/runtime-visuals')
from patch import edit

C = 'dil/render/dil_draw.cpp'

edit(C,
'''void DrawList::begin(ClipRect r)
{
    vtx_.clear();
    idx_.clear();
    cmds_.clear();
    clip_stack_.clear();
    tex_stack_.clear();
    path_.clear();
    xf_stack_.clear();
    alpha_stack_.clear();
    xf_ = Mat2D{};
    refresh_transform();
    alpha_      = 1.0f;
    alpha_flat_ = true;

    clip_stack_.push_back(r);
    tex_stack_.push_back(draw_shared().white_tex);
    cmds_.push_back(DrawCmd{ r, tex_stack_.back(), 0, 0 });
}''',
'''void DrawList::begin(ClipRect r)
{
    vtx_.clear();
    idx_.clear();
    cmds_.clear();
    clip_stack_.clear();
    tex_stack_.clear();
    path_.clear();
    xf_stack_.clear();
    alpha_stack_.clear();
    passes_.clear();
    pass_stack_.clear();
    shaders_.clear();
    xf_ = Mat2D{};
    refresh_transform();
    alpha_      = 1.0f;
    alpha_flat_ = true;

    clip_stack_.push_back(r);
    tex_stack_.push_back(draw_shared().white_tex);

    // Pass 0 is the screen, and is never drawn back into anything.
    DrawPass screen;
    screen.box = r;
    passes_.push_back(screen);
    pass_stack_.push_back(0);

    DrawCmd c;
    c.clip = r;
    c.tex  = tex_stack_.back();
    cmds_.push_back(c);
}

//-----------------------------------------------------------------------------
// Layers
//-----------------------------------------------------------------------------

int DrawList::begin_layer(ClipRect box)
{
    // A layer with nothing inside it is still a layer: whoever asked has an
    // end_layer to call, and giving back the screen would send the subtree
    // straight onto it.
    if (box.x1 <= box.x0) box.x1 = box.x0 + 1.0f;
    if (box.y1 <= box.y0) box.y1 = box.y0 + 1.0f;

    DrawPass p;
    p.box   = box;
    p.depth = (int)pass_stack_.size();
    passes_.push_back(p);

    const int id = (int)passes_.size() - 1;
    pass_stack_.push_back(id);

    // The subtree starts clipped to the layer and fully opaque: the opacity it
    // was given is applied once, where the layer is drawn back, which is the
    // whole point of drawing it into a texture first.
    clip_stack_.push_back(box);
    alpha_stack_.push_back(alpha_);
    alpha_      = 1.0f;
    alpha_flat_ = true;

    // The next primitive opens a command in the new pass rather than adding to
    // whatever was open in the old one.
    close_cmd();
    DrawCmd c;
    c.clip = box;
    c.tex  = tex_stack_.empty() ? 0 : tex_stack_.back();
    c.pass = id;
    c.idx_offset = (uint32_t)idx_.size();
    cmds_.push_back(c);

    return id;
}

void DrawList::end_layer(int pass, const EffectParams& fx, float alpha)
{
    if (pass <= 0 || pass >= (int)passes_.size())
        return;
    if (pass_stack_.empty() || pass_stack_.back() != pass)
        return;   // nesting the caller got wrong; better to draw nothing odd

    close_cmd();
    pass_stack_.pop_back();
    clip_stack_.pop_back();
    alpha_      = alpha_stack_.back();
    alpha_flat_ = alpha_ >= 1.0f;
    alpha_stack_.pop_back();

    // A blur is two passes over the same pixels, so it wants a scratch texture
    // the same size to hold the first.
    passes_[(size_t)pass].scratch =
        (fx.kind == EffectKind::Blur || fx.kind == EffectKind::Shadow) ? 1 : 0;

    // The quad that draws it back, in the parent pass. Its uv runs from the
    // bottom of the texture to the top, because a framebuffer's first row is
    // the bottom one and everything here counts rows from the top.
    const ClipRect& b = passes_[(size_t)pass].box;
    const uint32_t  tint = (uint32_t)((alpha < 0.0f ? 0.0f : (alpha > 1.0f ? 1.0f : alpha))
                                      * 255.0f + 0.5f) * 0x01000000u | 0x00FFFFFFu;

    open_cmd();
    DrawCmd& cmd = cmds_.back();
    cmd.tex_pass = pass;
    cmd.effect   = fx;

    const DrawIdx base = vtx_index();
    prim_reserve(6, 4);
    // Written straight rather than through prim_vtx(): the quad is in
    // framebuffer pixels already, and a transform in force inside the layer
    // must not be applied to it a second time.
    vtx_.push_back(DrawVert{ Vec2(b.x0, b.y0), Vec2(0.0f, 1.0f), tint });
    vtx_.push_back(DrawVert{ Vec2(b.x1, b.y0), Vec2(1.0f, 1.0f), tint });
    vtx_.push_back(DrawVert{ Vec2(b.x1, b.y1), Vec2(1.0f, 0.0f), tint });
    vtx_.push_back(DrawVert{ Vec2(b.x0, b.y1), Vec2(0.0f, 0.0f), tint });
    idx_.push_back(base);     idx_.push_back(base + 1); idx_.push_back(base + 2);
    idx_.push_back(base + 2); idx_.push_back(base + 3); idx_.push_back(base);
    close_cmd();

    // Anything after this goes in a fresh command: the one just written carries
    // a texture that is not the atlas and an effect that is not the next
    // primitive's.
    DrawCmd next;
    next.clip = clip_stack_.empty() ? ClipRect{} : clip_stack_.back();
    next.tex  = tex_stack_.empty() ? 0 : tex_stack_.back();
    next.pass = pass_stack_.empty() ? 0 : pass_stack_.back();
    next.idx_offset = (uint32_t)idx_.size();
    cmds_.push_back(next);
}

int DrawList::add_shader(const char* fragment_source)
{
    if (!fragment_source || !*fragment_source)
        return -1;
    // A frame with hundreds of distinct shaders is a screen doing something
    // else wrong, and the backend compiles each one it has not seen.
    if (shaders_.size() >= 64)
        return -1;
    for (size_t i = 0; i < shaders_.size(); ++i)
        if (shaders_[i] == fragment_source)
            return (int)i;
    shaders_.push_back(fragment_source);
    return (int)shaders_.size() - 1;
}

const char* DrawList::shader(int i) const
{
    if (i < 0 || (size_t)i >= shaders_.size())
        return nullptr;
    return shaders_[(size_t)i].c_str();
}''')

print('ok')
