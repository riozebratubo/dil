import sys
sys.path.insert(0, 'tests/runtime-visuals')
from patch import edit

H = 'dil/render/dil_draw.h'
C = 'dil/render/dil_draw.cpp'

# ---- the interface ---------------------------------------------------------
edit(H,
'''    //-- layers --------------------------------------------------------------
    //
    // Everything drawn between the two goes into a texture of its own instead
    // of onto the screen, and `end_layer` draws that texture back where it
    // belongs with the opacity and the effect in force.
    //
    // `box` is the framebuffer rectangle the subtree covers -- the item's
    // bounds, grown by whatever an effect reaches past them. Anything drawn
    // outside it is lost, so a blur or a shadow has to say how far it spreads
    // before the subtree is drawn.

    int  begin_layer(ClipRect box);
    void end_layer(int pass, const EffectParams& fx, float alpha = 1.0f);''',
'''    //-- layers --------------------------------------------------------------
    //
    // Everything drawn between the two goes into a texture of its own instead
    // of onto the screen, and `end_layer` draws that texture back where it
    // belongs with the opacity and the effect in force.
    //
    // Inside a layer nothing is transformed: `box` is the subtree's rectangle
    // in its own untransformed coordinates -- the item's frame, grown by
    // whatever an effect reaches past it -- and the subtree is drawn there as
    // if no transform were in force. The transforms are applied to the texture
    // instead, when it is drawn back: the ones in force when the layer began,
    // and then `own`, the item's own. So a turned item with a layer turns as a
    // picture, its children's clipping is exact however it is turned, and its
    // effects are done before it is turned rather than after.
    //
    // Anything drawn outside `box` is lost, so a blur or a shadow has to say
    // how far it spreads before the subtree is drawn.

    int  begin_layer(ClipRect box);
    void end_layer(int pass, const EffectParams& fx, float alpha = 1.0f,
                   const Mat2D* own = nullptr);

    // Whether no transform is in force: only then are the coordinates being
    // drawn in the framebuffer's, which is what clamping a layer to the
    // display needs to know.
    bool transform_flat() const { return xf_flat_; }''')

edit(H,
'''    std::vector<DrawPass>    passes_;
    std::vector<int>         pass_stack_;''',
'''    std::vector<DrawPass>    passes_;
    std::vector<int>         pass_stack_;
    std::vector<Mat2D>       layer_xf_stack_;   // the transform each open layer set aside''')

# ---- the implementation ------------------------------------------------------
edit(C,
'''    passes_.clear();
    pass_stack_.clear();
    shaders_.clear();''',
'''    passes_.clear();
    pass_stack_.clear();
    layer_xf_stack_.clear();
    shaders_.clear();''')

edit(C,
'''    // The subtree starts clipped to the layer and fully opaque: the opacity it
    // was given is applied once, where the layer is drawn back, which is the
    // whole point of drawing it into a texture first.
    clip_stack_.push_back(box);
    alpha_stack_.push_back(alpha_);
    alpha_      = 1.0f;
    alpha_flat_ = true;''',
'''    // The subtree starts untransformed, clipped to the layer and fully opaque.
    // The transform and the opacity are applied once, where the layer is drawn
    // back, which is the whole point of drawing it into a texture first.
    layer_xf_stack_.push_back(xf_);
    xf_ = Mat2D{};
    refresh_transform();

    clip_stack_.push_back(box);
    alpha_stack_.push_back(alpha_);
    alpha_      = 1.0f;
    alpha_flat_ = true;''')

edit(C,
'''void DrawList::end_layer(int pass, const EffectParams& fx, float alpha)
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
    alpha_stack_.pop_back();''',
'''void DrawList::end_layer(int pass, const EffectParams& fx, float alpha, const Mat2D* own)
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
    xf_ = layer_xf_stack_.back();
    layer_xf_stack_.pop_back();
    refresh_transform();''')

edit(C,
'''    const ClipRect& b = passes_[(size_t)pass].box;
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
    vtx_.push_back(DrawVert{ Vec2(b.x0, b.y0), Vec2(0.0f, 0.0f), tint });
    vtx_.push_back(DrawVert{ Vec2(b.x1, b.y0), Vec2(1.0f, 0.0f), tint });
    vtx_.push_back(DrawVert{ Vec2(b.x1, b.y1), Vec2(1.0f, 1.0f), tint });
    vtx_.push_back(DrawVert{ Vec2(b.x0, b.y1), Vec2(0.0f, 1.0f), tint });
    idx_.push_back(base);     idx_.push_back(base + 1); idx_.push_back(base + 2);
    idx_.push_back(base + 2); idx_.push_back(base + 3); idx_.push_back(base);
    close_cmd();''',
'''    const ClipRect  b = passes_[(size_t)pass].box;
    const uint32_t  tint = (uint32_t)((alpha < 0.0f ? 0.0f : (alpha > 1.0f ? 1.0f : alpha))
                                      * 255.0f + 0.5f) * 0x01000000u | 0x00FFFFFFu;

    // Through prim_vtx(), so the transforms in force outside the layer and
    // the item's own turn the whole picture, and the opacity outside it fades
    // it.
    if (own)
        push_transform(*own);

    open_cmd();
    DrawCmd& cmd = cmds_.back();
    cmd.tex_pass = pass;
    cmd.effect   = fx;

    const DrawIdx base = vtx_index();
    prim_reserve(6, 4);
    prim_vtx(Vec2(b.x0, b.y0), Vec2(0.0f, 0.0f), tint);
    prim_vtx(Vec2(b.x1, b.y0), Vec2(1.0f, 0.0f), tint);
    prim_vtx(Vec2(b.x1, b.y1), Vec2(1.0f, 1.0f), tint);
    prim_vtx(Vec2(b.x0, b.y1), Vec2(0.0f, 1.0f), tint);
    idx_.push_back(base);     idx_.push_back(base + 1); idx_.push_back(base + 2);
    idx_.push_back(base + 2); idx_.push_back(base + 3); idx_.push_back(base);
    close_cmd();

    if (own)
        pop_transform();''')

# ---- the item ---------------------------------------------------------------
R = 'dil/runtime/dil.cpp'
edit(R,
'''    // Opacity applies to the group rather than to each vertex when there is a
    // layer, so it is handed to end_layer() instead of pushed.
    const bool fade = c.dl && opacity < 1.0f && !layered;
    const bool turn = c.dl && transformed();''',
'''    // Opacity applies to the group rather than to each vertex when there is a
    // layer, so it is handed to end_layer() instead of pushed; so is the
    // item's own transform, which then turns the finished picture.
    const bool fade = c.dl && opacity < 1.0f && !layered;
    const bool turn = c.dl && transformed() && !layered;''')

edit(R,
'''        const Rect d = display();
        if (box.x0 < d.x)           box.x0 = d.x;
        if (box.y0 < d.y)           box.y0 = d.y;
        if (box.x1 > d.x + d.w)     box.x1 = d.x + d.w;
        if (box.y1 > d.y + d.h)     box.y1 = d.y + d.h;''',
'''        // Only when nothing turns or scales what is drawn: then the item's
        // coordinates are the display's, and a box beyond its edges is
        // texture nobody sees. Under a transform they are not, and the box
        // is kept whole.
        if (c.dl->transform_flat())
        {
            const Rect d = display();
            if (box.x0 < d.x)           box.x0 = d.x;
            if (box.y0 < d.y)           box.y0 = d.y;
            if (box.x1 > d.x + d.w)     box.x1 = d.x + d.w;
            if (box.y1 > d.y + d.h)     box.y1 = d.y + d.h;
        }''')

edit(R,
'''        c.dl->end_layer(pass, fx, opacity);''',
'''        if (transformed())
        {
            const Mat2D own = local_transform();
            c.dl->end_layer(pass, fx, opacity, &own);
        }
        else
        {
            c.dl->end_layer(pass, fx, opacity);
        }''')

print('ok')
