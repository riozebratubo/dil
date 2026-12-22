"""samplers, mipmaps and layer texture sizes in the Metal backend.
Not compiled here (no Apple toolchain); owed a Mac build."""
import pathlib
import sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
from patchlib import patch  # noqa: E402

patch('dil/render/dil_metal.mm', [
("""struct Target
{
    Tex  t;
    bool busy = false;""", """struct Target
{
    Tex  t;
    bool mips = false;   // layer.mipmap's copy, with a mip chain
    bool busy = false;"""),
("""bool make_texture(Tex& t, int w, int h, Format fmt, bool target)
{
    Ctx& c = M();
    MTLTextureDescriptor* d = [[MTLTextureDescriptor alloc] init];
    d.textureType = MTLTextureType2D;
    d.width       = (NSUInteger)w;
    d.height      = (NSUInteger)h;
    d.mipmapLevelCount = 1;""", """// How many levels a full mip chain of w x h has.
NSUInteger mip_levels(int w, int h)
{
    NSUInteger n = 1;
    int        m = w > h ? w : h;
    while (m > 1)
    {
        m >>= 1;
        ++n;
    }
    return n;
}

bool make_texture(Tex& t, int w, int h, Format fmt, bool target, bool mips = false)
{
    Ctx& c = M();
    MTLTextureDescriptor* d = [[MTLTextureDescriptor alloc] init];
    d.textureType = MTLTextureType2D;
    d.width       = (NSUInteger)w;
    d.height      = (NSUInteger)h;
    d.mipmapLevelCount = mips ? mip_levels(w, h) : 1;"""),
("""int take_target(int w, int h)
{
    Ctx& c = M();
    if (w <= 0 || h <= 0)
        return -1;
    if (w > kMaxTarget) w = kMaxTarget;
    if (h > kMaxTarget) h = kMaxTarget;
    for (size_t i = 0; i < c.targets.size(); ++i)
        if (!c.targets[i].busy && !c.targets[i].held && c.targets[i].t.w == w && c.targets[i].t.h == h)
        {
            c.targets[i].busy = true;
            c.targets[i].idle = 0;
            return (int)i;
        }
    Target t;
    if (!make_texture(t.t, w, h, Format::RGBA8, true))
        return -1;""", """int take_target(int w, int h, bool mips = false)
{
    Ctx& c = M();
    if (w <= 0 || h <= 0)
        return -1;
    if (w > kMaxTarget) w = kMaxTarget;
    if (h > kMaxTarget) h = kMaxTarget;
    for (size_t i = 0; i < c.targets.size(); ++i)
        if (!c.targets[i].busy && !c.targets[i].held && c.targets[i].t.w == w && c.targets[i].t.h == h &&
            c.targets[i].mips == mips)
        {
            c.targets[i].busy = true;
            c.targets[i].idle = 0;
            return (int)i;
        }
    Target t;
    t.mips = mips;
    if (!make_texture(t.t, w, h, Format::RGBA8, true, mips))
        return -1;"""),
# samplers
("""void end_pass(Recorder& r)
{""", """// The sampler state for a command's Sampler: Linear is the one
// every pass starts with; the other two are made the first time one is asked.
id<MTLSamplerState> sampler_for(Sampler s)
{
    Ctx& c = M();
    if (s == Sampler::Linear)
        return c.sampler;
    const int k = s == Sampler::Nearest ? 0 : 1;
    if (!c.sampler_s[k])
    {
        MTLSamplerDescriptor* sd = [[MTLSamplerDescriptor alloc] init];
        sd.minFilter    = k == 0 ? MTLSamplerMinMagFilterNearest : MTLSamplerMinMagFilterLinear;
        sd.magFilter    = k == 0 ? MTLSamplerMinMagFilterNearest : MTLSamplerMinMagFilterLinear;
        sd.mipFilter    = k == 0 ? MTLSamplerMipFilterNotMipmapped : MTLSamplerMipFilterLinear;
        sd.sAddressMode = MTLSamplerAddressModeClampToEdge;
        sd.tAddressMode = MTLSamplerAddressModeClampToEdge;
        sd.rAddressMode = MTLSamplerAddressModeClampToEdge;
        sd.normalizedCoordinates = YES;
        c.sampler_s[k] = [c.dev newSamplerStateWithDescriptor:sd];
        if (!c.sampler_s[k])
            return c.sampler;
    }
    return c.sampler_s[k];
}

void end_pass(Recorder& r)
{"""),
# make_mipmapped
("""void destroy_texture(TextureId tex)
{
    Ctx& c = M();
    Tex* t = tex_of(tex);
    if (!c.ready || !t)
        return;""", """bool make_mipmapped(TextureId tex)
{
    Ctx& c = M();
    Tex* t = tex_of(tex);
    if (!c.ready || !t || t->r8_as_rgba)
        return false;
    if (t->tex.mipmapLevelCount > 1)
        return true;
    // A texture of one level cannot grow more: a new one with the whole chain,
    // level 0 copied across in the pending upload blits (after the pixels that
    // are still on their way), the rest made from it.
    Tex n;
    if (!make_texture(n, t->w, t->h, Format::RGBA8, false, true))
        return false;
    if (!c.up_cb)
    {
        c.up_cb   = new_command_buffer();
        c.up_blit = c.up_cb ? [c.up_cb blitCommandEncoder] : nil;
        if (!c.up_blit)
        {
            c.up_cb = nil;
            return false;
        }
    }
    [c.up_blit copyFromTexture:t->tex
                   sourceSlice:0
                   sourceLevel:0
                  sourceOrigin:MTLOriginMake(0, 0, 0)
                    sourceSize:MTLSizeMake((NSUInteger)t->w, (NSUInteger)t->h, 1)
                     toTexture:n.tex
              destinationSlice:0
              destinationLevel:0
             destinationOrigin:MTLOriginMake(0, 0, 0)];
    [c.up_blit generateMipmapsForTexture:n.tex];
    t->tex = n.tex;
    return true;
}

void destroy_texture(TextureId tex)
{
    Ctx& c = M();
    Tex* t = tex_of(tex);
    if (!c.ready || !t)
        return;"""),
# pass size
("""                const int vw = (int)(p.box.x1 - p.box.x0 + 0.5f);
                const int vh = (int)(p.box.y1 - p.box.y0 + 0.5f);
                const int ti = take_target(vw, vh);""", """                // layer.textureSize: a texture of its own size, the box drawn scaled to fill it.
                const int vw = p.tex_w > 0 ? p.tex_w : (int)(p.box.x1 - p.box.x0 + 0.5f);
                const int vh = p.tex_h > 0 ? p.tex_h : (int)(p.box.y1 - p.box.y0 + 0.5f);
                const int ti = take_target(vw, vh);"""),
("""                const float fx0 = floorf(cmd.clip.x0 - ox), fx1 = ceilf(cmd.clip.x1 - ox);
                const float fy0 = floorf(cmd.clip.y0 - oy), fy1 = ceilf(cmd.clip.y1 - oy);""",
 """                // Box pixels to target pixels: 1 unless the layer has a texture size of its own.
                const float kx = pi == 0 ? 1.0f : (float)tw / (p.box.x1 - p.box.x0);
                const float ky = pi == 0 ? 1.0f : (float)th / (p.box.y1 - p.box.y0);
                const float fx0 = floorf((cmd.clip.x0 - ox) * kx), fx1 = ceilf((cmd.clip.x1 - ox) * kx);
                const float fy0 = floorf((cmd.clip.y0 - oy) * ky), fy1 = ceilf((cmd.clip.y1 - oy) * ky);"""),
# sampler per command: before the variant/main draw
("""                // A shader variant: its own pipeline and block for this one command.
                Pipe* vpipe = cmd.variant != Variant::None ? variant_pipe(cmd.variant) : nullptr;
                if (vpipe)
                {
                    const VariantParams* vparams =
                        cmd.vparams >= 0 && (size_t)cmd.vparams < dl.variant_params().size()
                            ? &dl.variant_params()[(size_t)cmd.vparams] : nullptr;
                    const FragBlock fv = frag_block(nullptr, 0, 0, 0, 0, premul, vparams);""",
 """                // How the texture is sampled.
                if (cmd.sampler != bound_sampler)
                {
                    [rec.enc setFragmentSamplerState:sampler_for(cmd.sampler) atIndex:0];
                    bound_sampler = cmd.sampler;
                }

                // A shader variant: its own pipeline and block for this one command.
                Pipe* vpipe = cmd.variant != Variant::None ? variant_pipe(cmd.variant) : nullptr;
                if (vpipe)
                {
                    const VariantParams* vparams =
                        cmd.vparams >= 0 && (size_t)cmd.vparams < dl.variant_params().size()
                            ? &dl.variant_params()[(size_t)cmd.vparams] : nullptr;
                    const FragBlock fv = frag_block(nullptr, 0, 0, 0, 0, premul, vparams);"""),
("""            int bound_premul = -1;""", """            int bound_premul = -1;
            Sampler bound_sampler = Sampler::Linear;   // begin_pass() set the Linear one"""),
# layer mipmaps after the level's effects
("""            made[(size_t)cmd.tex_pass] = result;
            ++g_stats.effect_passes;
        }
    }
""", """            made[(size_t)cmd.tex_pass] = result;
            ++g_stats.effect_passes;
        }

        // layer.mipmap: the finished texture copied into one
        // with a mip chain, which is then made, before the level above draws
        // it back. A blit encoder of its own, between the render passes.
        for (size_t pi = 1; pi < passes.size(); ++pi)
        {
            if (passes[pi].depth != level || !passes[pi].mipmap || hit[pi] || made[pi] < 0)
                continue;
            const int src = made[pi];
            const int w   = c.targets[(size_t)src].t.w, h = c.targets[(size_t)src].t.h;
            const int dst = take_target(w, h, true);
            if (dst < 0)
                continue;
            id<MTLBlitCommandEncoder> bl = [c.cb blitCommandEncoder];
            if (!bl)
                continue;
            [bl copyFromTexture:c.targets[(size_t)src].t.tex
                    sourceSlice:0
                    sourceLevel:0
                   sourceOrigin:MTLOriginMake(0, 0, 0)
                     sourceSize:MTLSizeMake((NSUInteger)w, (NSUInteger)h, 1)
                      toTexture:c.targets[(size_t)dst].t.tex
               destinationSlice:0
               destinationLevel:0
              destinationOrigin:MTLOriginMake(0, 0, 0)];
            [bl generateMipmapsForTexture:c.targets[(size_t)dst].t.tex];
            [bl endEncoding];
            made[pi] = dst;
        }
    }
"""),
# key
("""                mix_i(h, (int64_t)cm.tex);
                if (cm.tex_pass >= 0 && (size_t)cm.tex_pass < key.size())""", """                mix_i(h, (int64_t)cm.tex);
                mix_i(h, (int64_t)cm.sampler);
                if (cm.tex_pass >= 0 && (size_t)cm.tex_pass < key.size())"""),
])
print('ok')
