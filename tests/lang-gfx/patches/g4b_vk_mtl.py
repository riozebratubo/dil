"""blend modes that read the backdrop, in Vulkan and Metal.

The render pass is ended, the target under the quad copied into a backdrop
image, the pass re-opened with LOAD, and the quad drawn with the BlendShader
variant (blending off) reading the layer (binding 0 / texture 0) and the
backdrop (binding 3 / texture 3). Vulkan compile-checked; Metal unbuilt."""
import pathlib
import sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
from patchlib import patch  # noqa: E402

patch('dil/render/dil_vulkan.cpp', [
("""struct Screen   // what the pass at depth 0 draws into
{
    VkFramebuffer fb = VK_NULL_HANDLE;
    VkRenderPass  rp = VK_NULL_HANDLE;""", """struct Screen   // what the pass at depth 0 draws into
{
    VkFramebuffer fb = VK_NULL_HANDLE;
    VkRenderPass  rp = VK_NULL_HANDLE;
    // For a blend mode that reads the backdrop: the image, the
    // layout `rp` leaves it in, and the twin of `rp` that loads rather than clears.
    VkImage       img     = VK_NULL_HANDLE;
    VkImageLayout final   = VK_IMAGE_LAYOUT_UNDEFINED;
    VkRenderPass  rp_load = VK_NULL_HANDLE;"""),
("""    VkRenderPass rp_layer = VK_NULL_HANDLE, rp_present = VK_NULL_HANDLE, rp_xfer = VK_NULL_HANDLE;""",
 """    VkRenderPass rp_layer = VK_NULL_HANDLE, rp_present = VK_NULL_HANDLE, rp_xfer = VK_NULL_HANDLE;
    // The same three, loading what is there (re-opened after a backdrop copy).
    VkRenderPass rp_layer_load = VK_NULL_HANDLE, rp_present_load = VK_NULL_HANDLE, rp_xfer_load = VK_NULL_HANDLE;
    Tex           backdrop;                                   // the copy a blend mode reads, grown
    VkImageLayout backdrop_layout = VK_IMAGE_LAYOUT_UNDEFINED;
    std::vector<std::pair<VkDescriptorSet, VkDescriptorPool>> frame_sets;   // this frame's, let go after its fence"""),
("""VkRenderPass make_rp(VkImageLayout final_layout)
{
    Ctx& c = V();
    VkAttachmentDescription a{};
    a.format         = c.color;
    a.samples        = VK_SAMPLE_COUNT_1_BIT;
    a.loadOp         = VK_ATTACHMENT_LOAD_OP_CLEAR;
    a.storeOp        = VK_ATTACHMENT_STORE_OP_STORE;
    a.stencilLoadOp  = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    a.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    a.initialLayout  = VK_IMAGE_LAYOUT_UNDEFINED;""", """VkRenderPass make_rp(VkImageLayout final_layout, bool load = false)
{
    Ctx& c = V();
    VkAttachmentDescription a{};
    a.format         = c.color;
    a.samples        = VK_SAMPLE_COUNT_1_BIT;
    a.loadOp         = load ? VK_ATTACHMENT_LOAD_OP_LOAD : VK_ATTACHMENT_LOAD_OP_CLEAR;
    a.storeOp        = VK_ATTACHMENT_STORE_OP_STORE;
    a.stencilLoadOp  = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    a.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    a.initialLayout  = load ? VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL : VK_IMAGE_LAYOUT_UNDEFINED;"""),
("""    c.rp_present = make_rp(VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
    c.rp_xfer    = make_rp(VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);""", """    c.rp_present = make_rp(VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
    c.rp_xfer    = make_rp(VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    c.rp_layer_load   = make_rp(VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, true);
    c.rp_present_load = make_rp(VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, true);
    c.rp_xfer_load    = make_rp(VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, true);"""),
("""        if (c.rp_xfer)    VKT(vkDestroyRenderPass)(c.dev, c.rp_xfer, nullptr);""",
 """        if (c.rp_xfer)    VKT(vkDestroyRenderPass)(c.dev, c.rp_xfer, nullptr);
        if (c.rp_layer_load)   VKT(vkDestroyRenderPass)(c.dev, c.rp_layer_load, nullptr);
        if (c.rp_present_load) VKT(vkDestroyRenderPass)(c.dev, c.rp_present_load, nullptr);
        if (c.rp_xfer_load)    VKT(vkDestroyRenderPass)(c.dev, c.rp_xfer_load, nullptr);
        destroy_tex(c.backdrop, VK_NULL_HANDLE);"""),
# descriptor layout: the backdrop at binding 3
("""    VkDescriptorSetLayoutBinding b[3]{};
    b[0] = { 0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr };
    b[1] = { 1, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr };
    b[2] = { 2, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 1, VK_SHADER_STAGE_VERTEX_BIT, nullptr };
    VkDescriptorSetLayoutCreateInfo li{};
    li.sType        = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    li.bindingCount = 3;""", """    VkDescriptorSetLayoutBinding b[4]{};
    b[0] = { 0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr };
    b[1] = { 1, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr };
    b[2] = { 2, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 1, VK_SHADER_STAGE_VERTEX_BIT, nullptr };
    // A second texture, written only into the sets of the draws that read one (a
    // blend mode's backdrop); no other pipeline uses it, so the rest leave it unwritten.
    b[3] = { 3, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr };
    VkDescriptorSetLayoutCreateInfo li{};
    li.sType        = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    li.bindingCount = 4;"""),
("""            VkDescriptorPoolSize sizes[2] = { { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1024 },""",
 """            VkDescriptorPoolSize sizes[2] = { { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 2048 },"""),
# recycle this frame's sets after the fence
("""    for (auto& d : c.dead)
        destroy_tex(d.first, d.second);
    c.dead.clear();
    for (Buf& b : c.upload_bufs)""", """    for (auto& d : c.dead)
        destroy_tex(d.first, d.second);
    c.dead.clear();
    for (auto& s : c.frame_sets)
        c.free_sets.push_back(s);
    c.frame_sets.clear();
    for (Buf& b : c.upload_bufs)"""),
# screens
("""    Screen s;
    s.fb = c.swap_fbs[c.swap_index];
    s.rp = c.rp_present;""", """    Screen s;
    s.fb = c.swap_fbs[c.swap_index];
    s.rp = c.rp_present;
    s.img     = c.swap_imgs[c.swap_index];
    s.final   = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
    s.rp_load = c.rp_present_load;"""),
("""        Screen s;
        s.fb = fb;
        s.rp = c.rp_xfer;""", """        Screen s;
        s.fb = fb;
        s.rp = c.rp_xfer;
        s.img     = t.img;
        s.final   = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        s.rp_load = c.rp_xfer_load;"""),
# the draw
("""                // A shader variant: its own pipeline and block for this one command.
                Pipe* vpipe = cmd.variant != Variant::None ? variant_pipe(cmd.variant) : nullptr;
                if (vpipe)
                {
                    const VariantParams* vparams =
                        cmd.vparams >= 0 && (size_t)cmd.vparams < dl.variant_params().size()
                            ? &dl.variant_params()[(size_t)cmd.vparams] : nullptr;
                    const FragBlock fv = frag_block(nullptr, 0, 0, 0, 0, premul, vparams);
                    use_pipe(rec, pipe_for(*vpipe, cmd.blend));""", """                // A layer drawn back with a blend mode that reads the backdrop: the pass is
                // ended, the target under the quad copied, the pass re-opened loading what is there, and
                // the BlendShader writes the finished pixels, blending off.
                Pipe* bpipe = cmd.tex_pass >= 0 && blend_needs_shader(cmd.blend) ? variant_pipe(Variant::BlendShader) : nullptr;
                if (bpipe && bpipe->blend_off)
                {
                    const DrawIdx q = idx[cmd.idx_offset];
                    auto corner = [&](DrawIdx i) {
                        const Vec2 v = vtx[i].pos;
                        return Vec2((v.x - ox) * kx, (v.y - oy) * ky);
                    };
                    BackdropRegion br;
                    if (backdrop_region(corner(q), corner(q + 1), corner(q + 3), x, y, x + w, y + h, tw, th, br))
                    {
                        VkImage       src     = pi == 0 ? screen.img : c.targets[(size_t)made[pi]].t.img;
                        VkImageLayout src_fin = pi == 0 ? screen.final : VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
                        VkRenderPass  rp_load = pi == 0 ? screen.rp_load : c.rp_layer_load;
                        VkFramebuffer fb      = pi == 0 ? screen.fb : c.targets[(size_t)made[pi]].fb;
                        // The copy, grown to hold the region.
                        if (!c.backdrop.img || c.backdrop.w < br.w || c.backdrop.h < br.h)
                        {
                            if (c.backdrop.img)
                                c.dead.push_back({ c.backdrop, VK_NULL_HANDLE });
                            c.backdrop = Tex{};
                            const int bw = ((std::max(br.w, 1) + 63) & ~63), bh = ((std::max(br.h, 1) + 63) & ~63);
                            if (!make_image(c.backdrop, bw, bh, c.color, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, false))
                                c.backdrop = Tex{};
                            c.backdrop_layout = VK_IMAGE_LAYOUT_UNDEFINED;
                        }
                        VkDescriptorSet set = VK_NULL_HANDLE;
                        VkDescriptorPool pool = VK_NULL_HANDLE;
                        if (c.backdrop.img && rp_load && alloc_set(set, pool))
                        {
                            c.frame_sets.push_back({ set, pool });
                            end_pass(rec);
                            const VkPipelineStageFlags xfer = VK_PIPELINE_STAGE_TRANSFER_BIT;
                            barrier_levels(rec.cmd, src, 0, 1, src_fin, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                                           VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, xfer,
                                           VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT);
                            barrier_levels(rec.cmd, c.backdrop.img, 0, 1, c.backdrop_layout, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                                           VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, xfer, VK_ACCESS_SHADER_READ_BIT,
                                           VK_ACCESS_TRANSFER_WRITE_BIT);
                            VkImageCopy cp{};
                            cp.srcSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
                            cp.dstSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
                            cp.srcOffset      = { br.x, br.y, 0 };
                            cp.extent         = { (uint32_t)br.w, (uint32_t)br.h, 1 };
                            VKT(vkCmdCopyImage)(rec.cmd, src, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, c.backdrop.img,
                                                VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &cp);
                            barrier_levels(rec.cmd, c.backdrop.img, 0, 1, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                                           VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, xfer, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                                           VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT);
                            c.backdrop_layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
                            barrier_levels(rec.cmd, src, 0, 1, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                                           VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, xfer,
                                           VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_TRANSFER_READ_BIT,
                                           VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_COLOR_ATTACHMENT_READ_BIT);
                            begin_pass(rec, fb, rp_load, tw, th, transparent);
                            VKT(vkCmdSetScissor)(rec.cmd, 0, 1, &sc);

                            fill_set(set, tx->view, c.sampler);
                            VkDescriptorImageInfo bi{ c.sampler, c.backdrop.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
                            VkWriteDescriptorSet wb{};
                            wb.sType           = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
                            wb.dstSet          = set;
                            wb.dstBinding      = 3;
                            wb.descriptorCount = 1;
                            wb.descriptorType  = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
                            wb.pImageInfo      = &bi;
                            VKT(vkUpdateDescriptorSets)(c.dev, 1, &wb, 0, nullptr);

                            VariantParams bvp;
                            backdrop_params(cmd.blend, corner(q), corner(q + 1), corner(q + 3), br, c.backdrop.w,
                                            c.backdrop.h, false, bvp);
                            const FragBlock fb_ = frag_block(nullptr, 0, 0, 0, 0, true, &bvp);
                            const uint32_t  offs[2] = { ubo_block(fb_.d, sizeof fb_.d), off_v };
                            use_pipe(rec, bpipe->blend_off);
                            VKT(vkCmdBindDescriptorSets)(rec.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, c.pl, 0, 1, &set, 2, offs);
                            VKT(vkCmdDrawIndexed)(rec.cmd, cmd.elem_count, 1, cmd.idx_offset, 0, 0);
                            use_pipe(rec, main->blend_on);
                            continue;
                        }
                    }
                }

                // A shader variant: its own pipeline and block for this one command.
                Pipe* vpipe = cmd.variant != Variant::None ? variant_pipe(cmd.variant) : nullptr;
                if (vpipe)
                {
                    const VariantParams* vparams =
                        cmd.vparams >= 0 && (size_t)cmd.vparams < dl.variant_params().size()
                            ? &dl.variant_params()[(size_t)cmd.vparams] : nullptr;
                    const FragBlock fv = frag_block(nullptr, 0, 0, 0, 0, premul, vparams);
                    use_pipe(rec, pipe_for(*vpipe, cmd.blend));"""),
])

patch('dil/render/dil_metal.mm', [
("""    Pipe                      variants[(int)Variant::Count];   // the shader variants, made when first asked""",
 """    Pipe                      variants[(int)Variant::Count];   // the shader variants, made when first asked
    id<MTLTexture>            backdrop = nil;   // the copy a blend mode reads, grown"""),
("""void end_pass(Recorder& r)
{""", """// begin_pass(), loading what `tex` holds rather than clearing it (re-opened after a backdrop copy).
void reopen_pass(Recorder& r, id<MTLTexture> tex)
{
    MTLRenderPassDescriptor* rp = [MTLRenderPassDescriptor renderPassDescriptor];
    rp.colorAttachments[0].texture     = tex;
    rp.colorAttachments[0].loadAction  = MTLLoadActionLoad;
    rp.colorAttachments[0].storeAction = MTLStoreActionStore;
    r.enc      = [M().cb renderCommandEncoderWithDescriptor:rp];
    r.cur_pipe = nil;
    if (!r.enc)
        return;
    const MTLViewport vp = { 0.0, 0.0, (double)tex.width, (double)tex.height, 0.0, 1.0 };
    [r.enc setViewport:vp];
    [r.enc setCullMode:MTLCullModeNone];
    [r.enc setFragmentSamplerState:M().sampler atIndex:0];
}

void end_pass(Recorder& r)
{"""),
("""                // A shader variant: its own pipeline and block for this one command.
                Pipe* vpipe = cmd.variant != Variant::None ? variant_pipe(cmd.variant) : nullptr;
                if (vpipe)
                {""", """                // A layer drawn back with a blend mode that reads the backdrop: the encoder
                // is ended, the target under the quad blitted into the backdrop, a new one opened loading
                // what is there, and the BlendShader writes the finished pixels, blending off.
                Pipe* bpipe = cmd.tex_pass >= 0 && blend_needs_shader(cmd.blend) ? variant_pipe(Variant::BlendShader) : nullptr;
                if (bpipe && bpipe->blend_off)
                {
                    const DrawIdx q = dl.indices()[cmd.idx_offset];
                    auto corner = [&](DrawIdx i) {
                        const Vec2 v = dl.vertices()[i].pos;
                        return Vec2((v.x - ox) * kx, (v.y - oy) * ky);
                    };
                    BackdropRegion br;
                    id<MTLTexture> cur = pi == 0 ? screen.tex : c.targets[(size_t)made[pi]].t.tex;
                    if (cur && backdrop_region(corner(q), corner(q + 1), corner(q + 3), x, y, x + w, y + h, tw, th, br))
                    {
                        if (!c.backdrop || (int)c.backdrop.width < br.w || (int)c.backdrop.height < br.h)
                        {
                            MTLTextureDescriptor* d = [[MTLTextureDescriptor alloc] init];
                            d.textureType = MTLTextureType2D;
                            d.pixelFormat = kColor;
                            d.width       = (NSUInteger)((std::max(br.w, 1) + 63) & ~63);
                            d.height      = (NSUInteger)((std::max(br.h, 1) + 63) & ~63);
                            d.storageMode = MTLStorageModePrivate;
                            d.usage       = MTLTextureUsageShaderRead;
                            c.backdrop    = [c.dev newTextureWithDescriptor:d];
                        }
                        if (c.backdrop)
                        {
                            end_pass(rec);
                            id<MTLBlitCommandEncoder> bl = [c.cb blitCommandEncoder];
                            [bl copyFromTexture:cur
                                    sourceSlice:0
                                    sourceLevel:0
                                   sourceOrigin:MTLOriginMake((NSUInteger)br.x, (NSUInteger)br.y, 0)
                                     sourceSize:MTLSizeMake((NSUInteger)br.w, (NSUInteger)br.h, 1)
                                      toTexture:c.backdrop
                               destinationSlice:0
                               destinationLevel:0
                              destinationOrigin:MTLOriginMake(0, 0, 0)];
                            [bl endEncoding];
                            reopen_pass(rec, cur);
                            if (!rec.enc)
                                continue;
                            // What the pass set up at its start, again on the new encoder.
                            [rec.enc setVertexBuffer:vbuf offset:voff atIndex:0];
                            [rec.enc setVertexBytes:proj length:kVertBytes atIndex:1];
                            [rec.enc setScissorRect:sc];
                            bound_premul  = -1;
                            bound_sampler = Sampler::Linear;

                            VariantParams bvp;
                            backdrop_params(cmd.blend, corner(q), corner(q + 1), corner(q + 3), br,
                                            (int)c.backdrop.width, (int)c.backdrop.height, false, bvp);
                            const FragBlock fb_ = frag_block(nullptr, 0, 0, 0, 0, true, &bvp);
                            use_pipe(rec, bpipe->blend_off);
                            [rec.enc setFragmentBytes:fb_.d length:kFragBytes atIndex:0];
                            [rec.enc setFragmentTexture:tx->tex atIndex:0];
                            [rec.enc setFragmentTexture:c.backdrop atIndex:3];
                            [rec.enc setFragmentSamplerState:c.sampler atIndex:3];
                            [rec.enc drawIndexedPrimitives:MTLPrimitiveTypeTriangle
                                                indexCount:cmd.elem_count
                                                 indexType:MTLIndexTypeUInt32
                                               indexBuffer:ibuf
                                         indexBufferOffset:ioff + (size_t)cmd.idx_offset * sizeof(DrawIdx)];
                            use_pipe(rec, main->blend_on);
                            continue;
                        }
                    }
                }

                // A shader variant: its own pipeline and block for this one command.
                Pipe* vpipe = cmd.variant != Variant::None ? variant_pipe(cmd.variant) : nullptr;
                if (vpipe)
                {"""),
])
print('ok')
