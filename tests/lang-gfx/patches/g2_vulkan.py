"""shader variants in the Vulkan backend (dil_vulkan.cpp)."""
import pathlib
import sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
from patchlib import patch  # noqa: E402

patch('dil/render/dil_vulkan.cpp', [
("""    Pipe                pipes[7];           // by EffectKind (1..6) and the main program at 0""",
 """    Pipe                pipes[7];           // by EffectKind (1..6) and the main program at 0
    Pipe                variants[(int)Variant::Count];   // the shader variants, made when first asked"""),
("""        for (Pipe& p : c.pipes) free_pipe(p);""",
 """        for (Pipe& p : c.pipes) free_pipe(p);
        for (Pipe& p : c.variants) free_pipe(p);"""),
("""// A ShaderEffect's pipeline: its own SPIR-V when dilc embedded it, else the passthrough (the layer drawn as it is).""",
 """// A shader variant's pipeline, from the SPIR-V its feature registered; null when nothing did (the command
// is drawn with the main shader) or it would not build.
Pipe* variant_pipe(Variant v)
{
    Ctx& c = V();
    const int i = (int)v;
    if (i <= 0 || i >= (int)Variant::Count)
        return nullptr;
    Pipe& p = c.variants[i];
    if (p.tried)
        return p.blend_on ? &p : nullptr;
    const VariantShader* s = variant_shader(v);
    if (!s || !s->spirv)
        return nullptr;
    build_pipe(p, s->spirv, s->spirv_size, true);
    return p.blend_on ? &p : nullptr;
}

// A ShaderEffect's pipeline: its own SPIR-V when dilc embedded it, else the passthrough (the layer drawn as it is)."""),
("""FragBlock frag_block(const EffectParams* fx, int w, int h, float step_x, float step_y, bool premul)
{
    FragBlock b;
    memset(b.d, 0, sizeof b.d);""", """FragBlock frag_block(const EffectParams* fx, int w, int h, float step_x, float step_y, bool premul,
                     const VariantParams* vp = nullptr)
{
    FragBlock b;
    memset(b.d, 0, sizeof b.d);
    // A variant's 64 bytes: uP0..uP3 sit one after another in the block.
    if (vp)
        memcpy(b.d + sp::kFragUniform_uP0, vp->p, sizeof vp->p);"""),
("""                mix_i(h, (int64_t)cm.tex);
                if (cm.tex_pass >= 0 && (size_t)cm.tex_pass < key.size())
                    mix(h, &key[(size_t)cm.tex_pass], sizeof(uint64_t));""", """                mix_i(h, (int64_t)cm.tex);
                if (cm.tex_pass >= 0 && (size_t)cm.tex_pass < key.size())
                    mix(h, &key[(size_t)cm.tex_pass], sizeof(uint64_t));
                if (cm.variant != Variant::None)
                {
                    mix_i(h, (int64_t)cm.variant);
                    if (cm.vparams >= 0 && (size_t)cm.vparams < dl.variant_params().size())
                        mix(h, &dl.variant_params()[(size_t)cm.vparams], sizeof(VariantParams));
                }"""),
("""                bind_tex(rec, *tx, premul ? off_f1 : off_f0, off_v);
                VKT(vkCmdDrawIndexed)(rec.cmd, cmd.elem_count, 1, cmd.idx_offset, 0, 0);""", """                // A shader variant: its own pipeline and block for this one command.
                Pipe* vpipe = cmd.variant != Variant::None ? variant_pipe(cmd.variant) : nullptr;
                if (vpipe)
                {
                    const VariantParams* vparams =
                        cmd.vparams >= 0 && (size_t)cmd.vparams < dl.variant_params().size()
                            ? &dl.variant_params()[(size_t)cmd.vparams] : nullptr;
                    const FragBlock fv = frag_block(nullptr, 0, 0, 0, 0, premul, vparams);
                    use_pipe(rec, vpipe->blend_on);
                    bind_tex(rec, *tx, ubo_block(fv.d, sizeof fv.d), off_v);
                    VKT(vkCmdDrawIndexed)(rec.cmd, cmd.elem_count, 1, cmd.idx_offset, 0, 0);
                    use_pipe(rec, main->blend_on);
                    continue;
                }
                bind_tex(rec, *tx, premul ? off_f1 : off_f0, off_v);
                VKT(vkCmdDrawIndexed)(rec.cmd, cmd.elem_count, 1, cmd.idx_offset, 0, 0);"""),
])
print('ok')
