// dil_backend_shared.h -- what every dil::gpu backend does the same way.
//
// OpenGL, Direct3D 11 and Vulkan each draw a DrawList with the same loop: the
// passes deepest first, each command clipped to a scissor in its target's
// pixels, the layers' effects run on the way back, the layers' textures kept
// in a pool between frames. The parts of that with no graphics call in them
// were written out in every backend, and a fix to one (the scissor's outward
// rounding, the blur's halving chain, a pool that shrinks back) had to be made
// again in each. They are here once; a backend supplies only what touches its
// API, as the callable each template takes.
//
// Header only, and nothing here is part of DIL's public API: included by the
// backends alone (dil_gl.cpp, dil_d3d11.cpp, dil_vulkan.cpp).

#pragma once

#include "dil/render/dil_draw.h"

#include <math.h>
#include <stdint.h>
#include <string.h>
#include <vector>

namespace dil {
namespace gpu {
namespace shared {

//-----------------------------------------------------------------------------
// The layers' targets: a pool handed out by size
//-----------------------------------------------------------------------------
//
// A backend's Target is its own (a texture and framebuffer, three COM
// pointers, an image and its views); the pool needs three members of it:
//
//     bool busy;   // taken by a pass this frame
//     bool held;   // holds a cached layer between frames
//     int  idle;   // frames since it was last either

// No backend makes a layer texture past this on a side: a layer larger than
// this is a mistake somewhere, and the memory is real.
constexpr int kMaxTargetSide = 4096;

// A target nothing has held or used for this many frames is let go (a second
// at 60 Hz): a pool that grew for an animation shrinks back once it stops,
// and a blur that changes now and then does not make its scratch textures
// again every time.
constexpr int kTargetIdleFrames = 60;

// The size a target of w x h is made at. False: there is nothing to make.
inline bool target_size(int& w, int& h)
{
    if (w <= 0 || h <= 0)
        return false;
    if (w > kMaxTargetSide) w = kMaxTargetSide;
    if (h > kMaxTargetSide) h = kMaxTargetSide;
    return true;
}

// A free target `same(t)` says is the one wanted (its size, whether it has a
// mip chain), taken; -1 when the backend has to make one. An index rather
// than a pointer: taking another can grow the vector and move everything.
template <class Target, class Same>
int pool_take(std::vector<Target>& targets, Same same)
{
    for (size_t i = 0; i < targets.size(); ++i)
    {
        Target& t = targets[i];
        if (!t.busy && !t.held && same(t))
        {
            t.busy = true;
            t.idle = 0;
            return (int)i;
        }
    }
    return -1;
}

// The start of a frame: nothing is taken yet.
template <class Target>
void pool_release(std::vector<Target>& targets)
{
    for (Target& t : targets)
        t.busy = false;
}

// The end of a frame: the targets idle too long go (`drop(t)` lets go of what
// the backend made for one), and the caches that name targets by index follow
// the ones that stay. `aside` is the screen's cache while an off-screen render
// has its own in `cache` (CacheAside); empty otherwise.
template <class Target, class Drop>
void pool_trim(std::vector<Target>& targets, std::vector<CachedLayerSlot>& cache,
               std::vector<CachedLayerSlot>& aside, Drop drop)
{
    // (The frame thread's, kept between frames: a frame allocates nothing.)
    static std::vector<int> remap;
    remap.assign(targets.size(), -1);
    size_t kept = 0;
    for (size_t i = 0; i < targets.size(); ++i)
    {
        Target& t = targets[i];
        if (t.held || t.busy)
            t.idle = 0;
        else
            ++t.idle;
        if (t.idle > kTargetIdleFrames)
        {
            drop(t);
            continue;
        }
        remap[i] = (int)kept;
        if (kept != i)
            targets[kept] = std::move(t);
        ++kept;
    }
    targets.erase(targets.begin() + (ptrdiff_t)kept, targets.end());
    for (CachedLayerSlot& c : cache)
        c.target = c.target >= 0 ? remap[(size_t)c.target] : -1;
    for (CachedLayerSlot& c : aside)
        c.target = c.target >= 0 ? remap[(size_t)c.target] : -1;
}

// An off-screen render (render_to_rgba: a grab, a canvas) draws another list
// through the same loop, and that loop ends by making the list's layers the
// backend's cache -- so the screen's next frame found none of its own layers
// and drew every one again. For as long as one of these lives the screen's
// cache is set aside, its targets still held; what the off-screen list cached
// is let go when it ends.
template <class Target>
struct CacheAside
{
    std::vector<Target>&         targets;
    std::vector<CachedLayerSlot>& cache;
    std::vector<CachedLayerSlot>& aside;

    CacheAside(std::vector<Target>& t, std::vector<CachedLayerSlot>& c, std::vector<CachedLayerSlot>& a)
        : targets(t), cache(c), aside(a)
    {
        aside.swap(cache);
        cache.clear();
    }
    ~CacheAside()
    {
        for (const CachedLayerSlot& s : cache)
            if (s.target >= 0 && (size_t)s.target < targets.size())
                targets[(size_t)s.target].held = false;
        cache.swap(aside);
        aside.clear();
    }
    CacheAside(const CacheAside&)            = delete;
    CacheAside& operator=(const CacheAside&) = delete;
};

//-----------------------------------------------------------------------------
// A command's scissor
//-----------------------------------------------------------------------------

// Whole pixels of the target, rows counted from the top: [x0, x1) x [y0, y1).
struct Scissor
{
    int x0 = 0, y0 = 0, x1 = 0, y1 = 0;

    int  w() const { return x1 - x0; }
    int  h() const { return y1 - y0; }
    bool operator==(const Scissor& o) const { return x0 == o.x0 && y0 == o.y0 && x1 == o.x1 && y1 == o.y1; }
    bool operator!=(const Scissor& o) const { return !(*this == o); }
};

// How a pass's coordinates become its target's pixels: the screen's are its
// pixels already; a layer's are moved to its box's corner and, when the layer
// has a texture size of its own (layer.textureSize), scaled to fill it.
struct PassSpace
{
    float ox = 0.0f, oy = 0.0f;   // the box's corner
    float kx = 1.0f, ky = 1.0f;   // box pixels to target pixels
    int   tw = 0, th = 0;         // the target's size

    // The screen, w x h.
    static PassSpace screen(int w, int h)
    {
        PassSpace s;
        s.tw = w;
        s.th = h;
        return s;
    }
    // Layer `p`, drawn into a target of tw x th.
    static PassSpace layer(const DrawPass& p, int tw, int th)
    {
        PassSpace s;
        s.ox = p.box.x0;
        s.oy = p.box.y0;
        const float bw = p.box.x1 - p.box.x0, bh = p.box.y1 - p.box.y0;
        s.kx = bw > 0.0f ? (float)tw / bw : 1.0f;
        s.ky = bh > 0.0f ? (float)th / bh : 1.0f;
        s.tw = tw;
        s.th = th;
        return s;
    }
};

// The size layer `p` is drawn at: its own texture size when it has one, its
// box's otherwise.
inline void layer_draw_size(const DrawPass& p, int& w, int& h)
{
    w = p.tex_w > 0 ? p.tex_w : (int)(p.box.x1 - p.box.x0 + 0.5f);
    h = p.tex_h > 0 ? p.tex_h : (int)(p.box.y1 - p.box.y0 + 0.5f);
}

// The scissor `clip` comes to in a pass's target, inside the target and --
// `damage`, P14: the screen's commands on a partial frame -- inside what the
// frame redraws. False: nothing of the command is drawn.
//
// Whole pixels, rounded outward: truncating the width lost up to a pixel at
// the far edges, which is where a hairline drawn along a clipped item's edge
// sits -- a TextField's one-dp outline vanished under its layout's clip.
inline bool cmd_scissor(const ClipRect& clip, const PassSpace& s, const ClipRect* damage, Scissor& out)
{
    float fx0 = floorf((clip.x0 - s.ox) * s.kx), fx1 = ceilf((clip.x1 - s.ox) * s.kx);
    float fy0 = floorf((clip.y0 - s.oy) * s.ky), fy1 = ceilf((clip.y1 - s.oy) * s.ky);
    if (damage)
    {
        fx0 = fmaxf(fx0, floorf(damage->x0));
        fx1 = fminf(fx1, ceilf(damage->x1));
        fy0 = fmaxf(fy0, floorf(damage->y0));
        fy1 = fminf(fy1, ceilf(damage->y1));
    }
    // The scissor may not leave the target (Vulkan's must not; the others lose nothing by it).
    fx0 = fmaxf(fx0, 0.0f);
    fy0 = fmaxf(fy0, 0.0f);
    fx1 = fminf(fx1, (float)s.tw);
    fy1 = fminf(fy1, (float)s.th);
    if (!(fx1 > fx0 && fy1 > fy0))
        return false;
    out.x0 = (int)fx0;
    out.y0 = (int)fy0;
    out.x1 = (int)fx1;
    out.y1 = (int)fy1;
    return true;
}

// A vertex of the pass, in its target's pixels (what backdrop_region() takes).
inline Vec2 to_target(const PassSpace& s, Vec2 v) { return Vec2((v.x - s.ox) * s.kx, (v.y - s.oy) * s.ky); }

//-----------------------------------------------------------------------------
// A blur's passes
//-----------------------------------------------------------------------------
//
// Wider than a few pixels, a blur is run at half resolution: a quarter of the
// pixels and half the taps, and nothing a Gaussian that wide would show. The
// first pass reads the full-size layer between texels, which averages each
// 2 x 2 block on the way down -- correct, because it is premultiplied.
//
// Wider still, it runs on a smaller copy: the layer halved, and halved again,
// each step a 2 x 2 average through the linear filter (a blur of radius 0 is
// a copy), until the blur fits its 24 taps -- down to a sixteenth, so 384
// pixels. The first blur pass halves once more itself.

// One pass: target `to` (w x h), cleared and drawn whole with the blur
// program reading target `from`, with `fx` and the step between taps.
struct BlurPass
{
    int          to = -1, from = -1;
    int          w = 0, h = 0;
    EffectParams fx;
    float        step_x = 0.0f, step_y = 0.0f;
};

// The blur of `fx.radius` over target `si` (tw x th): every pass of it handed
// to `pass(const BlurPass&)`, the targets taken with `take(w, h)` (-1: none to
// be had). The target holding the result -- half size past a few pixels of
// radius; drawn back, the linear filter scales it up smoothly -- or -1 when
// the two it needs could not be had.
template <class Take, class Pass>
int run_blur(const EffectParams& fx, int si, int tw, int th, Take take, Pass pass)
{
    int want = fx.radius >= 8.0f ? 2 : 1;   // under it, a half-size copy is levels off
    while (want < 16 && fx.radius * kBlurReach / (float)want > 24.0f)
        want *= 2;
    int src = si, sw = tw, sh = th, got = 1;
    while (got * 2 < want)
    {
        const int dw = (sw + 1) / 2, dh = (sh + 1) / 2;
        const int d  = take(dw, dh);
        if (d < 0)
            break;
        BlurPass copy;
        copy.to      = d;
        copy.from    = src;
        copy.w       = dw;
        copy.h       = dh;
        copy.fx.kind = EffectKind::Blur;   // radius 0: a copy
        pass(copy);
        src = d;
        sw  = dw;
        sh  = dh;
        got *= 2;
    }
    const bool  half = want > 1;
    const int   bw   = half ? (sw + 1) / 2 : sw;
    const int   bh   = half ? (sh + 1) / 2 : sh;
    const float k    = (float)(half ? got * 2 : 1);

    const int across = take(bw, bh);
    const int down   = across >= 0 ? take(bw, bh) : -1;
    if (down < 0)
        return -1;

    BlurPass a;
    a.to        = across;
    a.from      = src;
    a.w         = bw;
    a.h         = bh;
    a.fx        = fx;
    a.fx.kind   = EffectKind::Blur;
    a.fx.radius = fx.radius / k;
    a.step_x    = (half ? 2.0f : 1.0f) / (float)sw;
    pass(a);

    BlurPass d = a;
    d.to     = down;
    d.from   = across;
    d.step_x = 0.0f;
    d.step_y = 1.0f / (float)bh;
    pass(d);
    return down;
}

//-----------------------------------------------------------------------------
// Projection and read-back
//-----------------------------------------------------------------------------

// An orthographic projection over a rectangle of pixels, column-major, with
// the origin at its top-left corner. Drawing into a layer's texture uses the
// layer's box, so the vertices need no adjusting: they are already in these
// coordinates. `flip_y`: y0 goes to -1 rather than +1 -- GL's layers, drawn
// the other way up, and Vulkan's clip space, where that is the top.
inline void ortho(float x0, float y0, float x1, float y1, bool flip_y, float out[16])
{
    const float L = x0, R = x1;
    const float T = flip_y ? y1 : y0;
    const float B = flip_y ? y0 : y1;
    const float m[16] = {
        2.0f / (R - L), 0.0f,           0.0f, 0.0f,
        0.0f,           2.0f / (T - B), 0.0f, 0.0f,
        0.0f,           0.0f,          -1.0f, 0.0f,
        (R + L) / (L - R), (T + B) / (B - T), 0.0f, 1.0f,
    };
    memcpy(out, m, sizeof m);
}

// `n` pixels read back from a target -- RGBA bytes, or BGRA -- into `out`:
// RGB (3 bytes a pixel) or RGBA, and straight alpha when `unpremultiply`
// (DIL draws premultiplied; a picture file is not).
inline void unpack_px(const uint8_t* src, bool bgra, size_t n, uint8_t* out, bool rgb, bool unpremultiply)
{
    for (size_t i = 0; i < n; ++i)
    {
        uint8_t r = src[i * 4 + (bgra ? 2 : 0)], g = src[i * 4 + 1], b = src[i * 4 + (bgra ? 0 : 2)], a = src[i * 4 + 3];
        if (unpremultiply)
        {
            if (a == 0)
                r = g = b = 0;
            else if (a != 255)
            {
                const int rr = (r * 255 + a / 2) / a, gg = (g * 255 + a / 2) / a, bb = (b * 255 + a / 2) / a;
                r = (uint8_t)(rr > 255 ? 255 : rr);
                g = (uint8_t)(gg > 255 ? 255 : gg);
                b = (uint8_t)(bb > 255 ? 255 : bb);
            }
        }
        if (rgb)
        {
            out[i * 3]     = r;
            out[i * 3 + 1] = g;
            out[i * 3 + 2] = b;
        }
        else
        {
            out[i * 4]     = r;
            out[i * 4 + 1] = g;
            out[i * 4 + 2] = b;
            out[i * 4 + 3] = a;
        }
    }
}

//-----------------------------------------------------------------------------
// The frame, pass by pass
//-----------------------------------------------------------------------------

// One pass while it is drawn: the screen (pass 0) or a layer into a target of
// its own. The backend's begin_screen() / begin_layer() may set `stencil_ok`
// and, for a target that came out another size than was asked, `vw` and `vh`;
// `space` and `damage` are worked out after it, by draw_passes().
struct Pass
{
    size_t          pi   = 0;
    const DrawPass* pass = nullptr;
    int             vw = 0, vh = 0;        // the target's size, pixels
    bool            stencil_ok = false;    // the target has a stencil for stencil-then-cover fills
    PassSpace       space;                 // the pass's coordinates to the target's pixels
    const ClipRect* damage = nullptr;      // P14: all of the screen that is drawn, or null

    bool screen() const { return pi == 0; }
};

// The effect a layer goes through before it is drawn back: `si` is the target
// it was drawn into, `result` the one that holds it afterwards. False: it
// could not be done (no program, no room), and the layer is drawn back as it
// was. Which passes an effect is made of is here, once; what a pass is --
// a framebuffer and a program, a render pass and a pipeline -- is the
// backend's:
//
//   bool fx_begin(dl, fx, si, tw, th)   its program found (false: none), the
//                                       state set that every pass of it wants,
//                                       and the target's size
//   bool fx_blur_ready()                the blur's own program is there
//   void fx_blur_pass(BlurPass)         one pass of a blur (run_blur())
//   void fx_shadow(fx, out, down, si, tw, th)
//                                       the shadow from the blurred `down`
//                                       into `out`, then layer `si` over it
//   void fx_filter(dl, fx, out, si, tw, th)
//                                       any other effect, a ShaderEffect
//                                       included: `si` through it into `out`
//   void fx_end()                       the state fx_begin() set, put back
template <class B>
bool run_effect(B& be, const DrawList& dl, const EffectParams& fx, int si, int& result)
{
    int tw = 0, th = 0;
    if (!be.fx_begin(dl, fx, si, tw, th))
        return false;
    bool done = false;
    if (fx.kind == EffectKind::Blur || fx.kind == EffectKind::Shadow)
    {
        // Halved and halved again until the blur fits its taps, then across
        // and down (run_blur()).
        const int down = be.fx_blur_ready()
                             ? run_blur(fx, si, tw, th, [&](int w, int h) { return be.take_target(w, h); },
                                        [&](const BlurPass& bp) { be.fx_blur_pass(bp); })
                             : -1;
        if (down >= 0 && fx.kind == EffectKind::Blur)
        {
            // Drawn back as it is: the linear filter scales a half-size blur
            // up smoothly.
            result = down;
            done   = true;
        }
        else if (down >= 0)
        {
            // The shadow, full size, from the blurred alpha; then the layer
            // itself over it, premultiplied onto premultiplied.
            const int out = be.take_target(tw, th);
            if (out >= 0)
            {
                be.fx_shadow(fx, out, down, si, tw, th);
                result = out;
                done   = true;
            }
        }
    }
    else
    {
        const int out = be.take_target(tw, th);
        if (out >= 0)
        {
            be.fx_filter(dl, fx, out, si, tw, th);
            result = out;
            done   = true;
        }
    }
    be.fx_end();
    return done;
}

// Draws `dl`: every backend's frame, which used to be the same three hundred
// lines in each of them with the graphics calls swapped. The order is here --
//
//   - last frame's texture for every layer whose key holds (match_layers());
//   - level by level, deepest first, since a layer has to be drawn before the
//     command that draws it back, which is in the pass above it: each pass's
//     commands, skipping what cannot be drawn and with the scissor worked out;
//     then the effects on the layers just finished; then their mipmaps;
//   - what was drawn kept for the next frame, and the pool trimmed
//
// -- and the backend `be` is what a target, a pass and a draw call are:
//
//   targets(), cache(), stats()        its pool, its layer cache, its counters
//   const std::vector<int>* made       set here: the target each pass is in, -1 for none
//   int  take_target(w, h)             a target from the pool, -1: no room
//   bool begin_screen(Pass&)           pass 0 opened (false: nothing drawn)
//   bool begin_layer(Pass&, ti)        a layer's pass opened into target ti
//   const ClipRect* screen_damage()    P14: what a partial frame draws, or null
//   void draw(Pass, cmd, scissor, src) one command; `src` is the target of the
//                                      layer it draws back, -1 for its own texture
//   void end_pass(Pass)
//   the fx_...() of run_effect()
//   int  mipmap(ti)                    target ti's mipmaps made: the target
//                                      that has them (ti itself, or another),
//                                      -1 when it could not be done
//   void trim()                        the pool trimmed (pool_trim())
//
// Every target is named by its index: taking another can move the vector they
// live in, so nothing holds a pointer across one.
template <class B>
void draw_passes(const DrawList& dl, int fb_w, int fb_h, B& be)
{
    const std::vector<DrawPass>& passes = dl.passes();
    const std::vector<DrawCmd>&  cmds   = dl.commands();
    // The frame's plan (dil_draw.h): which commands each pass holds, which
    // command draws each layer back and every layer's key -- worked out once,
    // by the damage tracker when it ran, and kept between frames so a frame
    // allocates nothing.
    LayerPlan&        plan = layer_plan(dl);
    std::vector<int>& made = plan.made;
    std::vector<char>& hit = plan.hit;
    // Last frame's texture for every layer whose key holds, found by what
    // drew it rather than by its number this frame.
    match_layers(dl, plan.key, be.cache(), be.targets(), hit, made);
    // For the textures a command or an effect names by a layer's key (DrawList::pass_of()).
    be.made = &made;

    // The depths there are, deepest first (pass_levels()): not every number
    // down from the deepest, which is past 1000 with a detached layer.
    for (const int level : plan.levels)
    {
        for (size_t pi = 0; pi < passes.size(); ++pi)
        {
            const DrawPass& p = passes[pi];
            if (p.depth != level)
                continue;
            if (hit[pi])
            {
                ++be.stats().layers_cached;
                continue;   // last frame's texture is this frame's
            }
            if (pi > 0)
                ++be.stats().layers_drawn;

            Pass ps;
            ps.pi   = pi;
            ps.pass = &p;
            ps.vw   = fb_w;
            ps.vh   = fb_h;
            if (pi == 0)
            {
                if (!be.begin_screen(ps))
                    continue;
            }
            else
            {
                // layer.textureSize: a texture of its own size, the box drawn
                // scaled to fill it.
                layer_draw_size(p, ps.vw, ps.vh);
                const int ti = be.take_target(ps.vw, ps.vh);
                made[pi]     = ti;
                if (ti < 0)
                    continue;   // out of memory; the layer simply is not drawn
                if (!be.begin_layer(ps, ti))
                    continue;
            }
            ps.space  = pi == 0 ? PassSpace::screen(ps.vw, ps.vh) : PassSpace::layer(p, ps.vw, ps.vh);
            ps.damage = pi == 0 ? be.screen_damage() : nullptr;

            // This pass's commands only (of_pass): every command for every
            // pass was passes x commands a frame.
            for (int ci : plan.of_pass[pi])
            {
                const DrawCmd& cmd = cmds[(size_t)ci];
                if (cmd.elem_count == 0 || cmd.clip.empty())
                    continue;
                // A fill by stencil and cover where there is no stencil would
                // cover its whole box: not drawn at all instead.
                if (cmd.stencil != StencilMode::None && !ps.stencil_ok)
                    continue;
                // The scissor, in the target's pixels: whole pixels rounded
                // outward, and -- P14 -- the screen's commands only inside
                // the damage.
                Scissor sc;
                if (!cmd_scissor(cmd.clip, ps.space, ps.damage, sc))
                    continue;
                // A layer being drawn back: whatever effect it carries has
                // already turned its texture into what is wanted, below; here
                // it is an ordinary textured quad. One that was never drawn
                // (no room) is left out.
                int src = -1;
                if (cmd.tex_pass >= 0)
                {
                    src = (size_t)cmd.tex_pass < made.size() ? made[(size_t)cmd.tex_pass] : -1;
                    if (src < 0)
                        continue;
                }
                be.draw(ps, cmd, sc, src);
            }
            be.end_pass(ps);
        }

        if (level == 0)
            continue;

        // The effects on the layers just finished, applied before the level
        // above draws them back: each layer's own command drawing it back
        // (back_by), not every command at every level -- a
        // ShaderEffectSource's layer is 1000 levels deep (begin_layer), and
        // each of those levels walked the whole list.
        for (size_t lp = 1; lp < passes.size(); ++lp)
        {
            if (passes[lp].depth != level || plan.back_by[lp] < 0)
                continue;
            const DrawCmd& cmd = cmds[(size_t)plan.back_by[lp]];
            if (cmd.tex_pass < 0 || !cmd.effect.any())
                continue;
            if ((size_t)cmd.tex_pass >= passes.size() || passes[(size_t)cmd.tex_pass].depth != level)
                continue;
            if (hit[(size_t)cmd.tex_pass])
                continue;   // the cached texture already has its effect
            const int si = made[(size_t)cmd.tex_pass];
            if (si < 0)
                continue;
            int result = -1;
            if (!run_effect(be, dl, cmd.effect, si, result))
                continue;
            made[(size_t)cmd.tex_pass] = result;
            ++be.stats().effect_passes;
        }

        // layer.mipmap: the finished texture's mipmaps, before the level above
        // draws it back. A cached one has them already.
        for (size_t pi = 1; pi < passes.size(); ++pi)
        {
            if (passes[pi].depth != level || !passes[pi].mipmap || hit[pi] || made[pi] < 0)
                continue;
            const int with = be.mipmap(made[pi]);
            if (with >= 0)
                made[pi] = with;
        }
    }

    //-- keep what was drawn for next frame --------------------------------
    for (size_t pi = 1; pi < passes.size(); ++pi)
    {
        if (hit[pi] || made[pi] < 0)
            continue;
        be.cache()[pi].key    = plan.key[pi];
        be.cache()[pi].target = made[pi];
        be.targets()[(size_t)made[pi]].held = true;
    }
    be.trim();
}

} // namespace shared
} // namespace gpu
} // namespace dil
