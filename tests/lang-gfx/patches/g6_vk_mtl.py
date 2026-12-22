"""The graphics work in the Vulkan and Metal backends: a variant's second texture is
another layer (DrawCmd::tex1) -- binding 3 of a set of this frame's in Vulkan,
[[texture(3)]] in Metal -- mixed into the cache key; C7's blur pyramid. The
same as g6_gl.py."""
import pathlib
import sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
from patchlib import patch  # noqa: E402

KEY_OLD = """                        mix(h, &dl.variant_params()[(size_t)cm.vparams], sizeof(VariantParams));
                }
                for (uint32_t k = cm.idx_offset;"""
KEY_NEW = """                        mix(h, &dl.variant_params()[(size_t)cm.vparams], sizeof(VariantParams));
                }
                // The layer a variant reads second.
                if (cm.tex1)
                {
                    const int sp = dl.pass_of(cm.tex1);
                    if (sp > 0 && (size_t)sp < key.size())
                        mix(h, &key[(size_t)sp], sizeof(uint64_t));
                }
                for (uint32_t k = cm.idx_offset;"""

PYRAMID_OLD = """                const bool  half = fx.radius >= 4.0f;
                const int   bw   = half ? (tw + 1) / 2 : tw;
                const int   bh   = half ? (th + 1) / 2 : th;
                const float k    = half ? 2.0f : 1.0f;
                const int across = take_target(bw, bh);"""


def pyramid(copy_pass):
    return """                // Wider still: on a copy halved and halved
                // again until the blur fits its taps; see dil_gl.cpp.
                int want = fx.radius >= 4.0f ? 2 : 1;
                while (want < 16 && fx.radius / (float)want > 24.0f)
                    want *= 2;
                int src = si, sw = tw, sh = th, got = 1;
                while (got * 2 < want)
                {
                    const int dw = (sw + 1) / 2, dh = (sh + 1) / 2;
                    const int d  = take_target(dw, dh);
                    if (d < 0)
                        break;
                    EffectParams copy;
                    copy.kind = EffectKind::Blur;
""" + copy_pass + """
                    src = d;
                    sw  = dw;
                    sh  = dh;
                    got *= 2;
                }
                const bool  half = want > 1;
                const int   bw   = half ? (sw + 1) / 2 : sw;
                const int   bh   = half ? (sh + 1) / 2 : sh;
                const float k    = (float)(half ? got * 2 : 1);
                const int across = take_target(bw, bh);"""


patch('dil/render/dil_vulkan.cpp', [
(KEY_OLD, KEY_NEW),
("""                    const FragBlock fv = frag_block(nullptr, 0, 0, 0, 0, premul, vparams);
                    use_pipe(rec, pipe_for(*vpipe, cmd.blend));
                    bind_tex(rec, *tx, ubo_block(fv.d, sizeof fv.d), off_v, cmd.sampler);""",
 """                    const FragBlock fv = frag_block(nullptr, 0, 0, 0, 0, premul, vparams);
                    use_pipe(rec, pipe_for(*vpipe, cmd.blend));
                    // Its second texture: the layer tagged tex1 at binding 3 of a set of this
                    // frame's; white where there is none.
                    VkDescriptorSet  set1  = VK_NULL_HANDLE;
                    VkDescriptorPool pool1 = VK_NULL_HANDLE;
                    if (cmd.tex1 && alloc_set(set1, pool1))
                    {
                        c.frame_sets.push_back({ set1, pool1 });
                        fill_set(set1, tx->view, cmd.sampler == Sampler::Linear ? c.sampler
                                                 : sampler_of(cmd.sampler == Sampler::Nearest ? 0 : 1));
                        VkImageView v1 = c.white.view;
                        const int   sp = dl.pass_of(cmd.tex1);
                        if (sp > 0 && (size_t)sp < made.size() && made[(size_t)sp] >= 0)
                            v1 = c.targets[(size_t)made[(size_t)sp]].t.view;
                        VkDescriptorImageInfo bi{ c.sampler, v1, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
                        VkWriteDescriptorSet  wb{};
                        wb.sType           = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
                        wb.dstSet          = set1;
                        wb.dstBinding      = 3;
                        wb.descriptorCount = 1;
                        wb.descriptorType  = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
                        wb.pImageInfo      = &bi;
                        VKT(vkUpdateDescriptorSets)(c.dev, 1, &wb, 0, nullptr);
                        const uint32_t offs[2] = { ubo_block(fv.d, sizeof fv.d), off_v };
                        VKT(vkCmdBindDescriptorSets)(rec.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, c.pl, 0, 1, &set1, 2, offs);
                    }
                    else
                        bind_tex(rec, *tx, ubo_block(fv.d, sizeof fv.d), off_v, cmd.sampler);"""),
(PYRAMID_OLD, pyramid("""                    into(d, blur->blend_off, c.targets[(size_t)src].t, frag_block(&copy, dw, dh, 0.0f, 0.0f, false));
                    end_pass(rec);""")),
("""                into(across, blur->blend_off, c.targets[(size_t)si].t, frag_block(&b1, bw, bh, k / (float)tw, 0.0f, false));""",
 """                into(across, blur->blend_off, c.targets[(size_t)src].t,
                     frag_block(&b1, bw, bh, (half ? 2.0f : 1.0f) / (float)sw, 0.0f, false));"""),
])

patch('dil/render/dil_metal.mm', [
(KEY_OLD, KEY_NEW),
("""                    [rec.enc setFragmentBytes:fv.d length:kFragBytes atIndex:0];
                    bound_premul = -1;   // the next ordinary command sets its block again
                    [rec.enc setFragmentTexture:tx->tex atIndex:0];""",
 """                    [rec.enc setFragmentBytes:fv.d length:kFragBytes atIndex:0];
                    bound_premul = -1;   // the next ordinary command sets its block again
                    [rec.enc setFragmentTexture:tx->tex atIndex:0];
                    // Its second texture: the layer tagged tex1, [[texture(3)]]; white where none.
                    if (cmd.tex1)
                    {
                        id<MTLTexture> t1 = c.white.tex;
                        const int      sp = dl.pass_of(cmd.tex1);
                        if (sp > 0 && (size_t)sp < made.size() && made[(size_t)sp] >= 0)
                            t1 = c.targets[(size_t)made[(size_t)sp]].t.tex;
                        [rec.enc setFragmentTexture:t1 atIndex:3];
                        [rec.enc setFragmentSamplerState:c.sampler atIndex:3];
                    }"""),
(PYRAMID_OLD, pyramid("""                    if (!into(d, blur->blend_off, c.targets[(size_t)src].t.tex, frag_block(&copy, dw, dh, 0.0f, 0.0f, false)))
                        break;
                    end_pass(rec);""")),
("""                bool drew = into(across, blur->blend_off, c.targets[(size_t)si].t.tex,
                                 frag_block(&b1, bw, bh, k / (float)tw, 0.0f, false));""",
 """                bool drew = into(across, blur->blend_off, c.targets[(size_t)src].t.tex,
                                 frag_block(&b1, bw, bh, (half ? 2.0f : 1.0f) / (float)sw, 0.0f, false));"""),
])
print('ok')
