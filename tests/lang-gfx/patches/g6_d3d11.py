"""The graphics work in the Direct3D 11 backend: a variant's second texture is
another layer (DrawCmd::tex1) at t1, mixed into the cache key; C7's blur
pyramid. The same as g6_gl.py."""
import pathlib
import sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
from patchlib import patch  # noqa: E402

patch('dil/render/dil_d3d11.cpp', [
("""                if (c.variant != Variant::None)
                {
                    mix_i(h, (int64_t)c.variant);
                    if (c.vparams >= 0 && (size_t)c.vparams < dl.variant_params().size())
                        mix(h, &dl.variant_params()[(size_t)c.vparams], sizeof(VariantParams));
                }
                for (uint32_t k = c.idx_offset;""",
 """                if (c.variant != Variant::None)
                {
                    mix_i(h, (int64_t)c.variant);
                    if (c.vparams >= 0 && (size_t)c.vparams < dl.variant_params().size())
                        mix(h, &dl.variant_params()[(size_t)c.vparams], sizeof(VariantParams));
                }
                // The layer a variant reads second.
                if (c.tex1)
                {
                    const int sp = dl.pass_of(c.tex1);
                    if (sp > 0 && (size_t)sp < key.size())
                        mix(h, &key[(size_t)sp], sizeof(uint64_t));
                }
                for (uint32_t k = c.idx_offset;"""),
("""                bind_texture(srv);
                // layer.blendMode: a blend state for this one command.""",
 """                bind_texture(srv);
                // A variant's second texture: the layer tagged
                // tex1, at t1; white where there is none.
                const bool t1_bound = vps && cmd.tex1;
                if (t1_bound)
                {
                    const int sp = dl.pass_of(cmd.tex1);
                    ID3D11ShaderResourceView* t1[1] = {
                        sp > 0 && (size_t)sp < made.size() && made[(size_t)sp] >= 0
                            ? b.targets[(size_t)made[(size_t)sp]].srv.Get() : b.white.Get() };
                    cx->PSSetShaderResources(1, 1, t1);
                }
                // layer.blendMode: a blend state for this one command."""),
("""                if (blended)
                    cx->OMSetBlendState(b.blend_on.Get(), blend_factor, 0xFFFFFFFFu);
                if (vps)
                    cx->PSSetShader(b.ps[0].Get(), nullptr, 0);""",
 """                if (blended)
                    cx->OMSetBlendState(b.blend_on.Get(), blend_factor, 0xFFFFFFFFu);
                if (t1_bound)
                {
                    ID3D11ShaderResourceView* none[1] = { nullptr };
                    cx->PSSetShaderResources(1, 1, none);
                }
                if (vps)
                    cx->PSSetShader(b.ps[0].Get(), nullptr, 0);"""),
("""                const bool  half = fx.radius >= 4.0f;
                const int   bw   = half ? (tw + 1) / 2 : tw;
                const int   bh   = half ? (th + 1) / 2 : th;
                const float k    = half ? 2.0f : 1.0f;

                const int across = take_target(bw, bh);""",
 """                // Wider still: on a copy halved and halved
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
                    float m[4];
                    proj_of(0.0f, 0.0f, (float)dw, (float)dh, m);
                    set_target(b.targets[(size_t)d].rtv.Get());
                    clear(b.targets[(size_t)d].rtv.Get(), 0, 0, 0, 0);
                    set_viewport(dw, dh);
                    full_scissor(dw, dh);
                    cx->PSSetShader(blur, nullptr, 0);
                    set_consts(m, 0.0f, 0.0f, &copy, dw, dh, 0.0f, 0.0f);
                    bind_texture(b.targets[(size_t)src].srv.Get());
                    draw_fx_quad(dw, dh);
                    src = d;
                    sw  = dw;
                    sh  = dh;
                    got *= 2;
                }
                const bool  half = want > 1;
                const int   bw   = half ? (sw + 1) / 2 : sw;
                const int   bh   = half ? (sh + 1) / 2 : sh;
                const float k    = (float)(half ? got * 2 : 1);

                const int across = take_target(bw, bh);"""),
("""                blur_pass(across, si, k / (float)tw, 0.0f);""",
 """                blur_pass(across, src, (half ? 2.0f : 1.0f) / (float)sw, 0.0f);"""),
])
print('ok')
