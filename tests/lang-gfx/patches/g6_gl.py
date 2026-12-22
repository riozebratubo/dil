"""The graphics work in the GL backend: a variant's second texture is another layer
(DrawCmd::tex1), mixed into the cache key of the pass drawing it; and C7, a
wide blur runs on a copy halved again and again until it fits its taps."""
import pathlib
import sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
from patchlib import patch  # noqa: E402

patch('dil/render/dil_gl.cpp', [
# The cache key: the layer read as the second texture.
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
                // The layer a variant reads second: deeper, so
                // its key is already worked out.
                if (c.tex1)
                {
                    const int sp = dl.pass_of(c.tex1);
                    if (sp > 0 && (size_t)sp < key.size())
                        mix(h, &key[(size_t)sp], sizeof(uint64_t));
                }
                for (uint32_t k = c.idx_offset;"""),
# The variant's draw binds it.
("""                    if (vp->u_p >= 0 && cmd.vparams >= 0 &&
                        (size_t)cmd.vparams < dl.variant_params().size())
                        GLX(Uniform4fv)(vp->u_p, 4, dl.variant_params()[(size_t)cmd.vparams].p);
                }""",
 """                    if (vp->u_p >= 0 && cmd.vparams >= 0 &&
                        (size_t)cmd.vparams < dl.variant_params().size())
                        GLX(Uniform4fv)(vp->u_p, 4, dl.variant_params()[(size_t)cmd.vparams].p);
                    // Its second texture: the layer tagged
                    // tex1, on unit 1; white where there is none.
                    if (vp->u_tex1 >= 0)
                    {
                        GLuint t1 = b.white;
                        const int sp = cmd.tex1 ? dl.pass_of(cmd.tex1) : -1;
                        if (sp > 0 && (size_t)sp < made.size() && made[(size_t)sp] >= 0)
                            t1 = b.targets[(size_t)made[(size_t)sp]].tex;
                        GLX(Uniform1i)(vp->u_tex1, 1);
                        GLX(ActiveTexture)(GL_TEXTURE0 + 1);
                        glBindTexture(GL_TEXTURE_2D, t1);
                        GLX(ActiveTexture)(GL_TEXTURE0);
                    }
                }"""),
# C7: the pyramid.
("""                const bool  half = fx.radius >= 4.0f;
                const int   bw   = half ? (tw + 1) / 2 : tw;
                const int   bh   = half ? (th + 1) / 2 : th;
                const float k    = half ? 2.0f : 1.0f;

                const int across = take_target(bw, bh);""",
 """                // Wider still, it runs on a smaller copy: the
                // layer halved, and halved again, each step a 2 x 2 average
                // through the linear filter (a blur of radius 0 is a copy),
                // until the blur fits its 24 taps -- down to a sixteenth, so
                // 384 pixels. The first blur pass halves once more itself.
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
                    into(d, *blur);
                    glBindTexture(GL_TEXTURE_2D, b.targets[(size_t)src].tex);
                    set_effect_uniforms(*blur, copy, dw, dh, 0.0f, 0.0f);
                    draw_fx_quad(b, dw, dh);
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
("""                into(across, *blur);
                glBindTexture(GL_TEXTURE_2D, b.targets[(size_t)si].tex);
                set_effect_uniforms(*blur, b1, bw, bh, k / (float)tw, 0.0f);""",
 """                into(across, *blur);
                glBindTexture(GL_TEXTURE_2D, b.targets[(size_t)src].tex);
                set_effect_uniforms(*blur, b1, bw, bh, (half ? 2.0f : 1.0f) / (float)sw, 0.0f);"""),
])
print('ok')
