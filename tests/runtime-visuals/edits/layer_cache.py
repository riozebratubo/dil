import sys
sys.path.insert(0, 'tests/runtime-visuals')
from patch import edit

G = 'dil/render/dil_gl.cpp'

# ---- a held target, and the cache ------------------------------------------
edit(G,
'''struct Target
{
    GLuint tex = 0;
    GLuint fbo = 0;
    int    w = 0, h = 0;
    bool   busy = false;   // taken by a pass this frame
};''',
'''struct Target
{
    GLuint tex = 0;
    GLuint fbo = 0;
    int    w = 0, h = 0;
    bool   busy = false;   // taken by a pass this frame
    bool   held = false;   // holds a cached layer between frames
};

// What a layer came to last frame. Keyed by the pass's place in the frame --
// the n-th layer drawn -- which stays put while the tree does, and carries a
// hash of everything that decides the result: the vertices drawn into it, the
// layers drawn into those, and the effect applied on the way back. The same
// hash two frames running means the same pixels, so the texture is reused and
// neither the layer nor its effect is drawn again.
struct CachedLayer
{
    uint64_t key    = 0;
    int      target = -1;
};''')

edit(G,
'''    std::vector<Target> targets;''',
'''    std::vector<Target>      targets;
    std::vector<CachedLayer> cache;   // indexed by pass number''')

# take_target skips what the cache is holding.
edit(G,
'''    for (size_t i = 0; i < b.targets.size(); ++i)
        if (!b.targets[i].busy && b.targets[i].w == w && b.targets[i].h == h)''',
'''    for (size_t i = 0; i < b.targets.size(); ++i)
        if (!b.targets[i].busy && !b.targets[i].held &&
            b.targets[i].w == w && b.targets[i].h == h)''')

# Targets nobody has used for a while are given back, so a layer whose size
# keeps changing does not leave a texture behind at every size it passed
# through.
edit(G,
'''void free_targets()
{
    for (Target& t : be().targets)
        t.busy = false;
}''',
'''void free_targets()
{
    for (Target& t : be().targets)
        t.busy = false;
}

// Drops every texture that is neither held by the cache nor was used this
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
        }
        if (t.tex) glDeleteTextures(1, &t.tex);
        if (t.fbo) GLX(DeleteFramebuffers)(1, &t.fbo);
    }
    b.targets.swap(kept);
    for (CachedLayer& c : b.cache)
        c.target = c.target >= 0 ? remap[(size_t)c.target] : -1;
}

// FNV-1a over bytes, which is all a cache key needs: it is compared with the
// previous frame's, not stored or sent anywhere.
inline void mix(uint64_t& h, const void* data, size_t n)
{
    const unsigned char* p = (const unsigned char*)data;
    for (size_t i = 0; i < n; ++i)
    {
        h ^= p[i];
        h *= 1099511628211ull;
    }
}

inline void mix_f(uint64_t& h, float f)  { mix(h, &f, sizeof(f)); }
inline void mix_i(uint64_t& h, int64_t v) { mix(h, &v, sizeof(v)); }''')

print('ok')
