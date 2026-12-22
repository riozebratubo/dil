import sys
sys.path.insert(0, 'tests/runtime-visuals')
from patch import edit

G = 'dil/render/dil_gl.cpp'

# idle counter on a target
edit(G,
'''    bool   busy = false;   // taken by a pass this frame
    bool   held = false;   // holds a cached layer between frames
};''',
'''    bool   busy = false;   // taken by a pass this frame
    bool   held = false;   // holds a cached layer between frames
    int    idle = 0;       // frames since it was last either
};''')

edit(G,
'''    for (size_t i = 0; i < b.targets.size(); ++i)
        if (!b.targets[i].busy && !b.targets[i].held &&
            b.targets[i].w == w && b.targets[i].h == h)
        {
            b.targets[i].busy = true;
            return (int)i;
        }''',
'''    for (size_t i = 0; i < b.targets.size(); ++i)
        if (!b.targets[i].busy && !b.targets[i].held &&
            b.targets[i].w == w && b.targets[i].h == h)
        {
            b.targets[i].busy = true;
            b.targets[i].idle = 0;
            return (int)i;
        }''')

edit(G,
'''// Drops every texture that is neither held by the cache nor was used this
// frame. Called at the end of one, so a pool that grew for an animation shrinks
// back once it stops -- and a layer whose size changes every frame keeps only
// the textures it is using now.
void trim_targets(const std::vector<bool>& used)
{
    Backend& b = be();
    std::vector<int> remap(b.targets.size(), -1);
    std::vector<Target> kept;
    kept.reserve(b.targets.size());
    for (size_t i = 0; i < b.targets.size(); ++i)
    {
        Target& t = b.targets[i];
        if (t.held || (i < used.size() && used[i]))
        {
            remap[i] = (int)kept.size();
            kept.push_back(t);
            continue;
        }''',
'''// Drops the textures nothing has held or used for a second. Called at the end
// of a frame, so a pool that grew for an animation shrinks back once it stops,
// and a layer whose size keeps changing does not leave a texture behind at
// every size it passed through. A second rather than at once, so a blur that
// changes now and then does not reallocate its scratch textures every time.
void trim_targets()
{
    Backend& b = be();
    std::vector<int> remap(b.targets.size(), -1);
    std::vector<Target> kept;
    kept.reserve(b.targets.size());
    for (size_t i = 0; i < b.targets.size(); ++i)
    {
        Target& t = b.targets[i];
        if (t.held || t.busy)
            t.idle = 0;
        else
            ++t.idle;
        if (t.idle <= 60)
        {
            remap[i] = (int)kept.size();
            kept.push_back(t);
            continue;
        }''')

# ---- keys, lookups, and skipping ------------------------------------------
edit(G,
'''    std::vector<int> made((size_t)passes.size(), -1);
    int deepest = 0;
    for (const DrawPass& p : passes)
        deepest = p.depth > deepest ? p.depth : deepest;
''',
'''    std::vector<int> made((size_t)passes.size(), -1);
    int deepest = 0;
    for (const DrawPass& p : passes)
        deepest = p.depth > deepest ? p.depth : deepest;

    //-- which layers are the same as last frame -----------------------------
    //
    // A layer's key covers its box, every vertex drawn into it, the keys of the
    // layers drawn into it, and the effect it goes through on the way back --
    // everything its result depends on, and nothing else. Worked out deepest
    // first, since a layer's key includes the keys of those inside it.
    const std::vector<DrawCmd>&  cmds = dl.commands();
    const std::vector<DrawVert>& vtx  = dl.vertices();
    const std::vector<DrawIdx>&  idx  = dl.indices();

    std::vector<std::vector<int>> of_pass(passes.size());
    std::vector<int>              back_by(passes.size(), -1);
    for (size_t ci = 0; ci < cmds.size(); ++ci)
    {
        const DrawCmd& c = cmds[ci];
        if (c.pass >= 0 && (size_t)c.pass < passes.size())
            of_pass[(size_t)c.pass].push_back((int)ci);
        if (c.tex_pass > 0 && (size_t)c.tex_pass < passes.size())
            back_by[(size_t)c.tex_pass] = (int)ci;
    }

    std::vector<uint64_t> key(passes.size(), 0);
    std::vector<char>     hit(passes.size(), 0);
    for (int level = deepest; level >= 1; --level)
    {
        for (size_t pi = 1; pi < passes.size(); ++pi)
        {
            if (passes[pi].depth != level)
                continue;

            uint64_t h = 1469598103934665603ull;
            const ClipRect& bx = passes[pi].box;
            mix_f(h, bx.x0); mix_f(h, bx.y0); mix_f(h, bx.x1); mix_f(h, bx.y1);

            for (int ci : of_pass[pi])
            {
                const DrawCmd& c = cmds[(size_t)ci];
                if (c.elem_count == 0)
                    continue;
                mix_f(h, c.clip.x0); mix_f(h, c.clip.y0);
                mix_f(h, c.clip.x1); mix_f(h, c.clip.y1);
                mix_i(h, (int64_t)c.tex);
                if (c.tex_pass >= 0 && (size_t)c.tex_pass < key.size())
                    mix(h, &key[(size_t)c.tex_pass], sizeof(uint64_t));
                for (uint32_t k = c.idx_offset; k < c.idx_offset + c.elem_count; ++k)
                    mix(h, &vtx[idx[k]], sizeof(DrawVert));
            }

            if (back_by[pi] >= 0)
            {
                const EffectParams& fx = cmds[(size_t)back_by[pi]].effect;
                mix_i(h, (int64_t)fx.kind);
                mix_f(h, fx.radius);
                mix_f(h, fx.offset_x);
                mix_f(h, fx.offset_y);
                mix_i(h, (int64_t)fx.color);
                mix_f(h, fx.amount);
                if (fx.kind == EffectKind::Custom)
                {
                    const char* src = dl.shader(fx.program);
                    if (src)
                        mix(h, src, strlen(src));
                    mix(h, fx.uniforms, sizeof(fx.uniforms));
                }
            }
            key[pi] = h;
        }
    }

    // Slots past the end of this frame's layers belong to layers that are
    // gone; what they held goes back to the pool.
    for (size_t s = passes.size(); s < b.cache.size(); ++s)
        if (b.cache[s].target >= 0)
            b.targets[(size_t)b.cache[s].target].held = false;
    b.cache.resize(passes.size());

    for (size_t pi = 1; pi < passes.size(); ++pi)
    {
        CachedLayer& c = b.cache[pi];
        if (c.target >= 0 && c.key == key[pi])
        {
            hit[pi]  = 1;
            made[pi] = c.target;
            continue;
        }
        // Different from last frame: whatever was kept is of no use now, and
        // can serve as a scratch texture for this very frame.
        if (c.target >= 0)
            b.targets[(size_t)c.target].held = false;
        c.target = -1;
        c.key    = 0;
    }
''')

edit(G,
'''            const DrawPass& p = passes[pi];
            if (p.depth != level)
                continue;

            int   vw = fb_w, vh = fb_h;''',
'''            const DrawPass& p = passes[pi];
            if (p.depth != level)
                continue;
            if (hit[pi])
                continue;   // last frame's texture is this frame's

            int   vw = fb_w, vh = fb_h;''')

edit(G,
'''            if ((size_t)cmd.tex_pass >= passes.size() ||
                passes[(size_t)cmd.tex_pass].depth != level)
                continue;
            const int si = made[(size_t)cmd.tex_pass];''',
'''            if ((size_t)cmd.tex_pass >= passes.size() ||
                passes[(size_t)cmd.tex_pass].depth != level)
                continue;
            if (hit[(size_t)cmd.tex_pass])
                continue;   // the cached texture already has its effect
            const int si = made[(size_t)cmd.tex_pass];''')

edit(G,
'''    //-- put it back ---------------------------------------------------------
    GLX(BindFramebuffer)(GL_FRAMEBUFFER, (GLuint)last_fbo);''',
'''    //-- keep what was drawn for next frame --------------------------------
    for (size_t pi = 1; pi < passes.size(); ++pi)
    {
        if (hit[pi] || made[pi] < 0)
            continue;
        b.cache[pi].key    = key[pi];
        b.cache[pi].target = made[pi];
        b.targets[(size_t)made[pi]].held = true;
    }
    trim_targets();

    //-- put it back ---------------------------------------------------------
    GLX(BindFramebuffer)(GL_FRAMEBUFFER, (GLuint)last_fbo);''')

print('ok')
