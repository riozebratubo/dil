"""fixed-function blend modes in Vulkan and Metal (a pipeline per
shader and mode, made when first asked), blend in their cache keys."""
import pathlib
import sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
from patchlib import patch  # noqa: E402

patch('dil/render/dil_vulkan.cpp', [
("""struct Pipe
{
    VkShaderModule frag     = VK_NULL_HANDLE;
    VkPipeline     blend_on = VK_NULL_HANDLE;
    VkPipeline     blend_off = VK_NULL_HANDLE;""", """struct Pipe
{
    VkShaderModule frag     = VK_NULL_HANDLE;
    VkPipeline     blend_on = VK_NULL_HANDLE;
    VkPipeline     blend_off = VK_NULL_HANDLE;
    VkPipeline     modes[(int)BlendMode::Count] = {};   // fixed-function blend modes, when first asked"""),
("""VkPipeline make_pipeline(VkShaderModule frag, bool blend)
{""", """VkPipeline make_pipeline(VkShaderModule frag, bool blend, BlendMode mode = BlendMode::Normal)
{"""),
("""    ba.alphaBlendOp        = VK_BLEND_OP_ADD;
    ba.colorWriteMask      = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;""",
 """    ba.alphaBlendOp        = VK_BLEND_OP_ADD;
    ba.colorWriteMask      = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
    // layer.blendMode's fixed-function modes, as dil_gl.cpp's set_blend().
    switch (mode)
    {
    case BlendMode::Add:
        ba.dstColorBlendFactor = VK_BLEND_FACTOR_ONE;
        ba.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
        break;
    case BlendMode::Multiply:
        ba.srcColorBlendFactor = VK_BLEND_FACTOR_DST_COLOR;
        break;
    case BlendMode::Screen:
        ba.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_COLOR;
        break;
    case BlendMode::Lighten:
        ba.dstColorBlendFactor = VK_BLEND_FACTOR_ONE;
        ba.colorBlendOp        = VK_BLEND_OP_MAX;
        break;
    default:
        break;
    }"""),
("""void free_pipe(Pipe& p)
{
    Ctx& c = V();""", """void free_pipe(Pipe& p)
{
    Ctx& c = V();
    for (VkPipeline& m : p.modes)
        if (m) VKT(vkDestroyPipeline)(c.dev, m, nullptr);"""),
("""// The program for an effect kind, made the first time it is asked for (a screen with no effect pays for none).""",
 """// The blending pipeline of `p` for a fixed-function blend mode; its own blend_on for Normal.
VkPipeline pipe_for(Pipe& p, BlendMode m)
{
    if (m == BlendMode::Normal || blend_needs_shader(m) || !p.frag)
        return p.blend_on;
    if (!p.modes[(int)m])
        p.modes[(int)m] = make_pipeline(p.frag, true, m);
    return p.modes[(int)m] ? p.modes[(int)m] : p.blend_on;
}

// The program for an effect kind, made the first time it is asked for (a screen with no effect pays for none)."""),
("""                    const FragBlock fv = frag_block(nullptr, 0, 0, 0, 0, premul, vparams);
                    use_pipe(rec, vpipe->blend_on);
                    bind_tex(rec, *tx, ubo_block(fv.d, sizeof fv.d), off_v, cmd.sampler);""",
 """                    const FragBlock fv = frag_block(nullptr, 0, 0, 0, 0, premul, vparams);
                    use_pipe(rec, pipe_for(*vpipe, cmd.blend));
                    bind_tex(rec, *tx, ubo_block(fv.d, sizeof fv.d), off_v, cmd.sampler);"""),
("""                bind_tex(rec, *tx, premul ? off_f1 : off_f0, off_v, cmd.sampler);
                VKT(vkCmdDrawIndexed)(rec.cmd, cmd.elem_count, 1, cmd.idx_offset, 0, 0);""",
 """                bind_tex(rec, *tx, premul ? off_f1 : off_f0, off_v, cmd.sampler);
                // layer.blendMode: a pipeline with that blend state for this one command.
                const bool blended = cmd.blend != BlendMode::Normal && !blend_needs_shader(cmd.blend);
                if (blended)
                    use_pipe(rec, pipe_for(*main, cmd.blend));
                VKT(vkCmdDrawIndexed)(rec.cmd, cmd.elem_count, 1, cmd.idx_offset, 0, 0);
                if (blended)
                    use_pipe(rec, main->blend_on);"""),
("""                mix_i(h, (int64_t)cm.tex);
                mix_i(h, (int64_t)cm.sampler);""", """                mix_i(h, (int64_t)cm.tex);
                mix_i(h, (int64_t)cm.sampler);
                mix_i(h, (int64_t)cm.blend);"""),
])

patch('dil/render/dil_metal.mm', [
("""struct Pipe
{
    id<MTLFunction>             frag      = nil;
    id<MTLRenderPipelineState>  blend_on  = nil;
    id<MTLRenderPipelineState>  blend_off = nil;""", """struct Pipe
{
    id<MTLFunction>             frag      = nil;
    id<MTLRenderPipelineState>  blend_on  = nil;
    id<MTLRenderPipelineState>  blend_off = nil;
    id<MTLRenderPipelineState>  modes[(int)BlendMode::Count];   // fixed-function blend modes, when first asked"""),
("""id<MTLRenderPipelineState> make_pipeline(id<MTLFunction> frag, bool blend)
{""", """id<MTLRenderPipelineState> make_pipeline(id<MTLFunction> frag, bool blend, BlendMode mode = BlendMode::Normal)
{"""),
("""    a.destinationAlphaBlendFactor = MTLBlendFactorOneMinusSourceAlpha;
    a.writeMask                   = MTLColorWriteMaskAll;""", """    a.destinationAlphaBlendFactor = MTLBlendFactorOneMinusSourceAlpha;
    a.writeMask                   = MTLColorWriteMaskAll;
    // layer.blendMode's fixed-function modes, as dil_gl.cpp's set_blend().
    switch (mode)
    {
    case BlendMode::Add:
        a.destinationRGBBlendFactor   = MTLBlendFactorOne;
        a.destinationAlphaBlendFactor = MTLBlendFactorOne;
        break;
    case BlendMode::Multiply:
        a.sourceRGBBlendFactor = MTLBlendFactorDestinationColor;
        break;
    case BlendMode::Screen:
        a.destinationRGBBlendFactor = MTLBlendFactorOneMinusSourceColor;
        break;
    case BlendMode::Lighten:
        a.destinationRGBBlendFactor = MTLBlendFactorOne;
        a.rgbBlendOperation         = MTLBlendOperationMax;
        break;
    default:
        break;
    }"""),
("""// A shader variant's pipeline, from the MSL its feature registered; null when nothing did (the command is""",
 """// The blending pipeline of `p` for a fixed-function blend mode; its own blend_on for Normal.
id<MTLRenderPipelineState> pipe_for(Pipe& p, BlendMode m)
{
    if (m == BlendMode::Normal || blend_needs_shader(m) || !p.frag)
        return p.blend_on;
    if (!p.modes[(int)m])
        p.modes[(int)m] = make_pipeline(p.frag, true, m);
    return p.modes[(int)m] ? p.modes[(int)m] : p.blend_on;
}

// A shader variant's pipeline, from the MSL its feature registered; null when nothing did (the command is"""),
("""                    const FragBlock fv = frag_block(nullptr, 0, 0, 0, 0, premul, vparams);
                    use_pipe(rec, vpipe->blend_on);""", """                    const FragBlock fv = frag_block(nullptr, 0, 0, 0, 0, premul, vparams);
                    use_pipe(rec, pipe_for(*vpipe, cmd.blend));"""),
("""                [rec.enc setFragmentTexture:tx->tex atIndex:0];
                [rec.enc drawIndexedPrimitives:MTLPrimitiveTypeTriangle
                                    indexCount:cmd.elem_count
                                     indexType:MTLIndexTypeUInt32
                                   indexBuffer:ibuf
                             indexBufferOffset:ioff + (size_t)cmd.idx_offset * sizeof(DrawIdx)];
            }
            end_pass(rec);""", """                [rec.enc setFragmentTexture:tx->tex atIndex:0];
                // layer.blendMode: a pipeline with that blend state for this one command.
                const bool blended = cmd.blend != BlendMode::Normal && !blend_needs_shader(cmd.blend);
                if (blended)
                    use_pipe(rec, pipe_for(*main, cmd.blend));
                [rec.enc drawIndexedPrimitives:MTLPrimitiveTypeTriangle
                                    indexCount:cmd.elem_count
                                     indexType:MTLIndexTypeUInt32
                                   indexBuffer:ibuf
                             indexBufferOffset:ioff + (size_t)cmd.idx_offset * sizeof(DrawIdx)];
                if (blended)
                    use_pipe(rec, main->blend_on);
            }
            end_pass(rec);"""),
("""                mix_i(h, (int64_t)cm.tex);
                mix_i(h, (int64_t)cm.sampler);""", """                mix_i(h, (int64_t)cm.tex);
                mix_i(h, (int64_t)cm.sampler);
                mix_i(h, (int64_t)cm.blend);"""),
])
print('ok')
