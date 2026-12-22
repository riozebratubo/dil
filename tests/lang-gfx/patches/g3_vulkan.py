"""samplers, mipmaps and layer texture sizes in the Vulkan backend.
Compile-checked here (NDK clang, -U__ANDROID__ -DDIL_HAVE_VULKAN); not run."""
import pathlib
import sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
from patchlib import patch  # noqa: E402

patch('dil/support/linux/dil_dl_vulkan.h', [
("""    X(vkCmdPipelineBarrier) X(vkCmdCopyBufferToImage) X(vkCmdCopyImageToBuffer)              \\""",
 """    X(vkCmdPipelineBarrier) X(vkCmdCopyBufferToImage) X(vkCmdCopyImageToBuffer)              \\
    X(vkCmdBlitImage) X(vkCmdCopyImage)                                                      \\"""),
])

patch('dil/render/dil_vulkan.cpp', [
("""    VkDescriptorSet set  = VK_NULL_HANDLE;
    VkDescriptorPool pool = VK_NULL_HANDLE;   // the pool `set` came from
    int             w = 0, h = 0;
    bool            used = false;
};""", """    VkDescriptorSet set  = VK_NULL_HANDLE;
    VkDescriptorPool pool = VK_NULL_HANDLE;   // the pool `set` came from
    // The same image with the Nearest and the Mipmap samplers,
    // made the first time a command asks.
    VkDescriptorSet  set_s[2]  = { VK_NULL_HANDLE, VK_NULL_HANDLE };
    VkDescriptorPool pool_s[2] = { VK_NULL_HANDLE, VK_NULL_HANDLE };
    uint32_t        levels = 1;   // mip levels
    int             w = 0, h = 0;
    bool            used = false;
};"""),
("""struct Target
{
    Tex         t;
    VkFramebuffer fb = VK_NULL_HANDLE;
    bool        busy = false;""", """struct Target
{
    Tex         t;
    VkFramebuffer fb = VK_NULL_HANDLE;   // none for a mip target, which is only copied and blitted into
    bool        mips = false;            // layer.mipmap's copy, with a mip chain
    bool        busy = false;"""),
("""bool make_image(Tex& t, int w, int h, VkFormat fmt, VkImageUsageFlags usage, bool r8_swizzle)
{
    Ctx& c = V();
    VkImageCreateInfo ii{};
    ii.sType         = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    ii.imageType     = VK_IMAGE_TYPE_2D;
    ii.format        = fmt;
    ii.extent        = { (uint32_t)w, (uint32_t)h, 1 };
    ii.mipLevels     = 1;""", """// How many levels a full mip chain of w x h has.
uint32_t mip_levels(int w, int h)
{
    uint32_t n = 1;
    int      m = w > h ? w : h;
    while (m > 1)
    {
        m >>= 1;
        ++n;
    }
    return n;
}

bool make_image(Tex& t, int w, int h, VkFormat fmt, VkImageUsageFlags usage, bool r8_swizzle,
                uint32_t levels = 1)
{
    Ctx& c = V();
    VkImageCreateInfo ii{};
    ii.sType         = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    ii.imageType     = VK_IMAGE_TYPE_2D;
    ii.format        = fmt;
    ii.extent        = { (uint32_t)w, (uint32_t)h, 1 };
    ii.mipLevels     = levels;"""),
("""    vi.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
    if (r8_swizzle)""", """    vi.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, levels, 0, 1 };
    t.levels            = levels;
    if (r8_swizzle)"""),
# barrier over a range of levels, and the mip chain
("""// A command buffer of its own for uploads, run to completion at once.""",
 """// The same, over `count` levels from `base` (mip chains).
void barrier_levels(VkCommandBuffer cmd, VkImage img, uint32_t base, uint32_t count, VkImageLayout from,
                    VkImageLayout to, VkPipelineStageFlags src, VkPipelineStageFlags dst, VkAccessFlags sa,
                    VkAccessFlags da)
{
    VkImageMemoryBarrier b{};
    b.sType               = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    b.srcAccessMask       = sa;
    b.dstAccessMask       = da;
    b.oldLayout           = from;
    b.newLayout           = to;
    b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image               = img;
    b.subresourceRange    = { VK_IMAGE_ASPECT_COLOR_BIT, base, count, 0, 1 };
    VKT(vkCmdPipelineBarrier)(cmd, src, dst, 0, 0, nullptr, 0, nullptr, 1, &b);
}

// Copies level 0 of `from` (in shader-read, w x h) into level 0 of `to` -- a
// fresh image of `levels` levels -- and makes the rest by halving, each level
// blitted from the one before; `from` ends as it began and `to` all in
// shader-read.
void record_mip_copy(VkCommandBuffer cmd, VkImage from, VkImage to, int w, int h, uint32_t levels)
{
    const VkPipelineStageFlags xfer = VK_PIPELINE_STAGE_TRANSFER_BIT;
    const VkPipelineStageFlags frag = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    barrier_levels(cmd, from, 0, 1, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                   frag | VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, xfer,
                   VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT);
    barrier_levels(cmd, to, 0, levels, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                   VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, xfer, 0, VK_ACCESS_TRANSFER_WRITE_BIT);
    VkImageCopy cp{};
    cp.srcSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
    cp.dstSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
    cp.extent         = { (uint32_t)w, (uint32_t)h, 1 };
    VKT(vkCmdCopyImage)(cmd, from, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, to, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &cp);
    barrier_levels(cmd, from, 0, 1, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                   xfer, frag, VK_ACCESS_TRANSFER_READ_BIT, VK_ACCESS_SHADER_READ_BIT);

    int mw = w, mh = h;
    for (uint32_t i = 1; i < levels; ++i)
    {
        barrier_levels(cmd, to, i - 1, 1, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                       xfer, xfer, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT);
        const int nw = mw > 1 ? mw / 2 : 1, nh = mh > 1 ? mh / 2 : 1;
        VkImageBlit bl{};
        bl.srcSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, i - 1, 0, 1 };
        bl.srcOffsets[1]  = { mw, mh, 1 };
        bl.dstSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, i, 0, 1 };
        bl.dstOffsets[1]  = { nw, nh, 1 };
        VKT(vkCmdBlitImage)(cmd, to, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, to, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1,
                            &bl, VK_FILTER_LINEAR);
        barrier_levels(cmd, to, i - 1, 1, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                       xfer, frag, VK_ACCESS_TRANSFER_READ_BIT, VK_ACCESS_SHADER_READ_BIT);
        mw = nw;
        mh = nh;
    }
    barrier_levels(cmd, to, levels - 1, 1, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                   xfer, frag, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT);
}

// A command buffer of its own for uploads, run to completion at once."""),
# descriptor sets per sampler
("""// The set for a texture: its image and the frame's uniform buffer, whose offsets are dynamic.
bool write_set(Tex& t)
{
    Ctx& c = V();
    if (!alloc_set(t.set, t.pool))
        return false;
    VkDescriptorImageInfo ii{ c.sampler, t.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };""",
 """// Writes a set: the image `view` with `smp`, and the frame's uniform buffer, whose offsets are dynamic.
void fill_set(VkDescriptorSet set, VkImageView view, VkSampler smp);

// The set for a texture: its image and the frame's uniform buffer, whose offsets are dynamic.
bool write_set(Tex& t)
{
    Ctx& c = V();
    if (!alloc_set(t.set, t.pool))
        return false;
    fill_set(t.set, t.view, c.sampler);
    return true;
}

void fill_set(VkDescriptorSet set, VkImageView view, VkSampler smp)
{
    Ctx& c = V();
    Tex t;
    t.set  = set;
    t.view = view;
    VkDescriptorImageInfo ii{ smp, t.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };"""),
("""    VKT(vkUpdateDescriptorSets)(c.dev, 3, w, 0, nullptr);
    return true;
}""", """    VKT(vkUpdateDescriptorSets)(c.dev, 3, w, 0, nullptr);
}

// The sampler for Sampler::Nearest (0) or Sampler::Mipmap (1), made the first time one is asked for.
VkSampler sampler_of(int which)
{
    Ctx& c = V();
    if (!c.sampler_s[which])
    {
        VkSamplerCreateInfo si{};
        si.sType        = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
        si.magFilter    = which == 0 ? VK_FILTER_NEAREST : VK_FILTER_LINEAR;
        si.minFilter    = which == 0 ? VK_FILTER_NEAREST : VK_FILTER_LINEAR;
        si.mipmapMode   = which == 0 ? VK_SAMPLER_MIPMAP_MODE_NEAREST : VK_SAMPLER_MIPMAP_MODE_LINEAR;
        si.addressModeU = si.addressModeV = si.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        si.maxLod       = which == 0 ? 0.25f : 1000.0f;
        if (!ok(VKT(vkCreateSampler)(c.dev, &si, nullptr, &c.sampler_s[which]), "vkCreateSampler"))
            return c.sampler;
    }
    return c.sampler_s[which];
}

// The set a command binds for `t` with `s`: its own, or one for the other sampler, made when first asked.
VkDescriptorSet set_for(Tex& t, Sampler s)
{
    if (s == Sampler::Linear)
        return t.set;
    const int k = s == Sampler::Nearest ? 0 : 1;
    if (!t.set_s[k])
    {
        if (!alloc_set(t.set_s[k], t.pool_s[k]))
            return t.set;
        fill_set(t.set_s[k], t.view, sampler_of(k));
    }
    return t.set_s[k];
}"""),
("""    if (t.set)    c.free_sets.push_back({ t.set, t.pool });   // rewritten for the next texture""",
 """    if (t.set)    c.free_sets.push_back({ t.set, t.pool });   // rewritten for the next texture
    for (int k = 0; k < 2; ++k)
        if (t.set_s[k]) c.free_sets.push_back({ t.set_s[k], t.pool_s[k] });"""),
# take_target with mips
("""int take_target(int w, int h)
{
    Ctx& c = V();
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
    Target t;""", """int take_target(int w, int h, bool mips = false)
{
    Ctx& c = V();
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
    if (mips)
    {
        // layer.mipmap's copy: only copied and blitted into, never drawn into.
        t.mips = true;
        if (!make_image(t.t, w, h, c.color, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
                                                VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                        false, mip_levels(w, h)) ||
            !write_set(t.t))
        {
            destroy_tex(t.t, VK_NULL_HANDLE);
            return -1;
        }
        t.t.used = true;
        t.busy   = true;
        c.targets.push_back(t);
        return (int)c.targets.size() - 1;
    }"""),
("""    if (!make_image(t.t, w, h, c.color, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, false) ||
        !write_set(t.t))""", """    if (!make_image(t.t, w, h, c.color,
                    VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
                    false) ||
        !write_set(t.t))"""),
# bind_tex with sampler
("""void bind_tex(Recorder& r, const Tex& t, uint32_t frag_off, uint32_t vert_off)
{
    const uint32_t offs[2] = { frag_off, vert_off };
    VKT(vkCmdBindDescriptorSets)(r.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, V().pl, 0, 1, &t.set, 2, offs);
}""", """void bind_tex(Recorder& r, const Tex& t, uint32_t frag_off, uint32_t vert_off, Sampler s = Sampler::Linear)
{
    const uint32_t  offs[2] = { frag_off, vert_off };
    VkDescriptorSet set     = set_for(const_cast<Tex&>(t), s);
    VKT(vkCmdBindDescriptorSets)(r.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, V().pl, 0, 1, &set, 2, offs);
}"""),
# make_mipmapped
("""void destroy_texture(TextureId tex)
{
    Ctx& c = V();
    Tex* t = tex_of(tex);""", """bool make_mipmapped(TextureId tex)
{
    Ctx& c = V();
    Tex* t = tex_of(tex);
    if (!c.ready || !t || t->levels > 1)
        return t && t->levels > 1;
    // Its pixels have to be there first.
    if (!flush_uploads_now())
        return false;
    Tex n;
    const uint32_t levels = mip_levels(t->w, t->h);
    if (!make_image(n, t->w, t->h, VK_FORMAT_R8G8B8A8_UNORM,
                    VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                    false, levels))
    {
        destroy_tex(n, VK_NULL_HANDLE);
        return false;
    }
    OneShot o = one_shot_begin();
    bool    good = o.ok_;
    if (good)
    {
        record_mip_copy(o.cmd, t->img, n.img, t->w, t->h, levels);
        good = one_shot_end(o);
    }
    if (!good)
    {
        destroy_tex(n, VK_NULL_HANDLE);
        return false;
    }
    // The old image goes the way a destroyed texture does; the sets stay and
    // are pointed at the new view.
    Tex old = *t;
    old.set = VK_NULL_HANDLE;
    old.set_s[0] = old.set_s[1] = VK_NULL_HANDLE;
    c.dead.push_back({ old, VK_NULL_HANDLE });
    t->img    = n.img;
    t->mem    = n.mem;
    t->view   = n.view;
    t->levels = levels;
    fill_set(t->set, t->view, c.sampler);
    for (int k = 0; k < 2; ++k)
        if (t->set_s[k])
            fill_set(t->set_s[k], t->view, sampler_of(k));
    return true;
}

void destroy_texture(TextureId tex)
{
    Ctx& c = V();
    Tex* t = tex_of(tex);"""),
# texture size in the layer pass
("""                vw = (int)(p.box.x1 - p.box.x0 + 0.5f);
                vh = (int)(p.box.y1 - p.box.y0 + 0.5f);
                const int ti = take_target(vw, vh);
                made[pi] = ti;
                if (ti < 0)
                    continue;
                begin_pass(rec, c.targets[(size_t)ti].fb, c.rp_layer, c.targets[(size_t)ti].t.w, c.targets[(size_t)ti].t.h, transparent);""",
 """                // layer.textureSize: a texture of its own size, the box drawn scaled to fill it.
                vw = p.tex_w > 0 ? p.tex_w : (int)(p.box.x1 - p.box.x0 + 0.5f);
                vh = p.tex_h > 0 ? p.tex_h : (int)(p.box.y1 - p.box.y0 + 0.5f);
                const int ti = take_target(vw, vh);
                made[pi] = ti;
                if (ti < 0)
                    continue;
                begin_pass(rec, c.targets[(size_t)ti].fb, c.rp_layer, c.targets[(size_t)ti].t.w, c.targets[(size_t)ti].t.h, transparent);"""),
("""                const float fx0 = floorf(cmd.clip.x0 - ox), fx1 = ceilf(cmd.clip.x1 - ox);
                const float fy0 = floorf(cmd.clip.y0 - oy), fy1 = ceilf(cmd.clip.y1 - oy);""",
 """                // Box pixels to target pixels: 1 unless the layer has a texture size of its own.
                const float kx = pi == 0 ? 1.0f : (float)vw / (p.box.x1 - p.box.x0);
                const float ky = pi == 0 ? 1.0f : (float)vh / (p.box.y1 - p.box.y0);
                const float fx0 = floorf((cmd.clip.x0 - ox) * kx), fx1 = ceilf((cmd.clip.x1 - ox) * kx);
                const float fy0 = floorf((cmd.clip.y0 - oy) * ky), fy1 = ceilf((cmd.clip.y1 - oy) * ky);"""),
("""                    const FragBlock fv = frag_block(nullptr, 0, 0, 0, 0, premul, vparams);
                    use_pipe(rec, vpipe->blend_on);
                    bind_tex(rec, *tx, ubo_block(fv.d, sizeof fv.d), off_v);""",
 """                    const FragBlock fv = frag_block(nullptr, 0, 0, 0, 0, premul, vparams);
                    use_pipe(rec, vpipe->blend_on);
                    bind_tex(rec, *tx, ubo_block(fv.d, sizeof fv.d), off_v, cmd.sampler);"""),
("""                bind_tex(rec, *tx, premul ? off_f1 : off_f0, off_v);
                VKT(vkCmdDrawIndexed)(rec.cmd, cmd.elem_count, 1, cmd.idx_offset, 0, 0);""",
 """                bind_tex(rec, *tx, premul ? off_f1 : off_f0, off_v, cmd.sampler);
                VKT(vkCmdDrawIndexed)(rec.cmd, cmd.elem_count, 1, cmd.idx_offset, 0, 0);"""),
("""            made[(size_t)cmd.tex_pass] = result;
            ++g_stats.effect_passes;
        }
    }
""", """            made[(size_t)cmd.tex_pass] = result;
            ++g_stats.effect_passes;
        }

        // layer.mipmap: the finished texture copied into one
        // with a mip chain, made by blits, before the level above draws it
        // back. Outside any render pass, between them.
        for (size_t pi = 1; pi < passes.size(); ++pi)
        {
            if (passes[pi].depth != level || !passes[pi].mipmap || hit[pi] || made[pi] < 0)
                continue;
            if (rec.in_pass)
                end_pass(rec);
            const int src = made[pi];
            const int w   = c.targets[(size_t)src].t.w, h = c.targets[(size_t)src].t.h;
            const int dst = take_target(w, h, true);
            if (dst < 0)
                continue;
            record_mip_copy(rec.cmd, c.targets[(size_t)src].t.img, c.targets[(size_t)dst].t.img, w, h,
                            c.targets[(size_t)dst].t.levels);
            made[pi] = dst;
        }
    }
"""),
# key
("""            uint64_t h = 1469598103934665603ull;
            const ClipRect& bx = passes[pi].box;
            mix_f(h, bx.x0); mix_f(h, bx.y0); mix_f(h, bx.x1); mix_f(h, bx.y1);
            for (int ci : of_pass[pi])""", """            uint64_t h = 1469598103934665603ull;
            const ClipRect& bx = passes[pi].box;
            mix_f(h, bx.x0); mix_f(h, bx.y0); mix_f(h, bx.x1); mix_f(h, bx.y1);
            mix_i(h, passes[pi].tex_w); mix_i(h, passes[pi].tex_h); mix_i(h, passes[pi].mipmap);
            for (int ci : of_pass[pi])"""),
])
print('ok')
