"""shader variants in the Metal backend (dil_metal.mm). Not compiled
here (no Apple toolchain on the Windows machine): read twice, owed a Mac build."""
import pathlib
import sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
from patchlib import patch  # noqa: E402

patch('dil/render/dil_metal.mm', [
("""constexpr size_t     kFragBytes   = ms::kFragUniformSize;       // 48: also the ShaderEffect block's size""",
 """constexpr size_t     kFragBytes   = ms::kFragUniformSize;       // 112; a ShaderEffect's block is its first 48"""),
("""static_assert(kFragBytes == 48, "the fragment uniform block is std140's 48 bytes");""",
 """// 48 bytes of the built-ins' own and a shader variant's uP0..uP3.
static_assert(kFragBytes == 112, "the fragment uniform block is std140's 112 bytes");"""),
("""    Pipe                      pipes[7];   // by EffectKind (1..5) and the main program at 0""",
 """    Pipe                      pipes[7];   // by EffectKind (1..5) and the main program at 0
    Pipe                      variants[(int)Variant::Count];   // the shader variants, made when first asked"""),
("""// A ShaderEffect's pipeline: its own MSL when dilc embedded it (entry point dil_effect), else the passthrough (the""",
 """// A shader variant's pipeline, from the MSL its feature registered; null when nothing did (the command is
// drawn with the main shader) or it would not build.
Pipe* variant_pipe(Variant v)
{
    Ctx& c = M();
    const int i = (int)v;
    if (i <= 0 || i >= (int)Variant::Count)
        return nullptr;
    Pipe& p = c.variants[i];
    if (p.tried)
        return p.blend_on ? &p : nullptr;
    const VariantShader* s = variant_shader(v);
    if (!s || !s->msl || !s->msl_entry)
        return nullptr;
    build_pipe(p, s->msl, s->msl_entry, true);
    return p.blend_on ? &p : nullptr;
}

// A ShaderEffect's pipeline: its own MSL when dilc embedded it (entry point dil_effect), else the passthrough (the"""),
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
        memcpy(b.d + ms::kFragUniform_uP0, vp->p, sizeof vp->p);"""),
("""                if (bound_premul != (int)premul)
                {
                    [rec.enc setFragmentBytes:(premul ? f1.d : f0.d) length:kFragBytes atIndex:0];
                    bound_premul = (int)premul;
                }
                [rec.enc setFragmentTexture:tx->tex atIndex:0];""", """                // A shader variant: its own pipeline and block for this one command.
                Pipe* vpipe = cmd.variant != Variant::None ? variant_pipe(cmd.variant) : nullptr;
                if (vpipe)
                {
                    const VariantParams* vparams =
                        cmd.vparams >= 0 && (size_t)cmd.vparams < dl.variant_params().size()
                            ? &dl.variant_params()[(size_t)cmd.vparams] : nullptr;
                    const FragBlock fv = frag_block(nullptr, 0, 0, 0, 0, premul, vparams);
                    use_pipe(rec, vpipe->blend_on);
                    [rec.enc setFragmentBytes:fv.d length:kFragBytes atIndex:0];
                    bound_premul = -1;   // the next ordinary command sets its block again
                    [rec.enc setFragmentTexture:tx->tex atIndex:0];
                    [rec.enc drawIndexedPrimitives:MTLPrimitiveTypeTriangle
                                        indexCount:cmd.elem_count
                                         indexType:MTLIndexTypeUInt32
                                       indexBuffer:ibuf
                                 indexBufferOffset:ioff + (size_t)cmd.idx_offset * sizeof(DrawIdx)];
                    use_pipe(rec, main->blend_on);
                    continue;
                }
                if (bound_premul != (int)premul)
                {
                    [rec.enc setFragmentBytes:(premul ? f1.d : f0.d) length:kFragBytes atIndex:0];
                    bound_premul = (int)premul;
                }
                [rec.enc setFragmentTexture:tx->tex atIndex:0];"""),
])
print('ok')

patch('dil/render/dil_metal.mm', [
("""                mix_i(h, (int64_t)cm.tex);
                if (cm.tex_pass >= 0 && (size_t)cm.tex_pass < key.size())
                    mix(h, &key[(size_t)cm.tex_pass], sizeof(uint64_t));
                for (uint32_t k = cm.idx_offset; k < cm.idx_offset + cm.elem_count; ++k)""", """                mix_i(h, (int64_t)cm.tex);
                if (cm.tex_pass >= 0 && (size_t)cm.tex_pass < key.size())
                    mix(h, &key[(size_t)cm.tex_pass], sizeof(uint64_t));
                if (cm.variant != Variant::None)
                {
                    mix_i(h, (int64_t)cm.variant);
                    if (cm.vparams >= 0 && (size_t)cm.vparams < dl.variant_params().size())
                        mix(h, &dl.variant_params()[(size_t)cm.vparams], sizeof(VariantParams));
                }
                for (uint32_t k = cm.idx_offset; k < cm.idx_offset + cm.elem_count; ++k)"""),
])
print('ok2')
