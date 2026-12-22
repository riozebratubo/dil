import io
import sys
sys.path.insert(0, 'tests/runtime-visuals')
from patch import edit

G = 'dil/render/dil_gl.cpp'

edit(G,
'''struct Backend
{
    GLuint program = 0;
    GLint  u_proj  = -1;
    GLint  u_tex   = -1;''',
'''struct Backend
{
    GLuint program = 0;
    GLint  u_proj  = -1;
    GLint  u_tex   = -1;
    GLint  u_premul = -1;   // 1 while drawing a layer back''')

edit(G,
'''    b.u_tex  = GLX(GetUniformLocation)(b.program, "uTex");''',
'''    b.u_tex  = GLX(GetUniformLocation)(b.program, "uTex");
    b.u_premul = GLX(GetUniformLocation)(b.program, "uPremulSrc");''')

edit(G,
'''    GLX(BlendFuncSeparate)(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE,
                           GL_ONE_MINUS_SRC_ALPHA);''',
'''    // Premultiplied: see kFragmentBody.
    GLX(BlendFuncSeparate)(GL_ONE, GL_ONE_MINUS_SRC_ALPHA, GL_ONE,
                           GL_ONE_MINUS_SRC_ALPHA);''')

# ---- per pass and per command ---------------------------------------------
edit(G,
'''            glViewport(0, 0, (GLsizei)vw, (GLsizei)vh);
            GLX(UseProgram)(b.program);
            GLX(Uniform1i)(b.u_tex, 0);
            GLX(UniformMatrix4fv)(b.u_proj, 1, GL_FALSE, proj);''',
'''            glViewport(0, 0, (GLsizei)vw, (GLsizei)vh);
            GLX(UseProgram)(b.program);
            GLX(Uniform1i)(b.u_tex, 0);
            GLX(UniformMatrix4fv)(b.u_proj, 1, GL_FALSE, proj);
            GLX(Uniform1f)(b.u_premul, 0.0f);
            bool premul = false;''')

edit(G,
'''                    const int ti = (size_t)cmd.tex_pass < made.size()
                                       ? made[(size_t)cmd.tex_pass] : -1;
                    if (ti < 0)
                        continue;
                    glBindTexture(GL_TEXTURE_2D, b.targets[(size_t)ti].tex);
                }
                else
                {
                    glBindTexture(GL_TEXTURE_2D, (GLuint)(cmd.tex ? cmd.tex : b.white));
                }''',
'''                    const int ti = (size_t)cmd.tex_pass < made.size()
                                       ? made[(size_t)cmd.tex_pass] : -1;
                    if (ti < 0)
                        continue;
                    glBindTexture(GL_TEXTURE_2D, b.targets[(size_t)ti].tex);
                    if (!premul)
                    {
                        GLX(Uniform1f)(b.u_premul, 1.0f);
                        premul = true;
                    }
                }
                else
                {
                    glBindTexture(GL_TEXTURE_2D, (GLuint)(cmd.tex ? cmd.tex : b.white));
                    if (premul)
                    {
                        GLX(Uniform1f)(b.u_premul, 0.0f);
                        premul = false;
                    }
                }''')

# ---- the effect loop, with half-resolution blurs ---------------------------
p = G
s = io.open(p, encoding='utf-8', newline='').read()
CR = chr(13) + chr(10)
NL = CR if CR in s else chr(10)

start = s.index('        // The effects on the layers just finished, applied before the level')
end   = s.index('    //-- keep what was drawn for next frame', start)
body  = s[start:end]
close = body.rindex('    }')   # the brace closing `for (int level ...)`

NEW = r'''        // The effects on the layers just finished, applied before the level
        // above draws them back. Every target is named by its index: taking
        // another can move the vector they live in.
        if (level == 0)
            continue;
        for (const DrawCmd& cmd : dl.commands())
        {
            if (cmd.tex_pass < 0 || !cmd.effect.any())
                continue;
            if ((size_t)cmd.tex_pass >= passes.size() ||
                passes[(size_t)cmd.tex_pass].depth != level)
                continue;
            if (hit[(size_t)cmd.tex_pass])
                continue;   // the cached texture already has its effect
            const int si = made[(size_t)cmd.tex_pass];
            if (si < 0)
                continue;

            const EffectParams& fx = cmd.effect;
            const Program* pr = fx.kind == EffectKind::Custom
                                    ? custom_program(dl.shader(fx.program))
                                    : effect_program(fx.kind);
            if (!pr || !pr->prog)
                continue;

            const int tw = b.targets[(size_t)si].w;
            const int th = b.targets[(size_t)si].h;

            // Each pass replaces its target, so nothing blends and nothing is
            // scissored until the effect is done.
            glDisable(GL_SCISSOR_TEST);
            glDisable(GL_BLEND);
            glClearColor(0.0f, 0.0f, 0.0f, 0.0f);

            // Flipped, like the layer pass: the quad's top, where v = 0 is
            // sampled, is written into row 0. A pass that did not flip would
            // turn the picture over.
            auto into = [&](int ti, const Program& prog) {
                const int w = b.targets[(size_t)ti].w;
                const int h = b.targets[(size_t)ti].h;
                float m[16];
                ortho(0.0f, 0.0f, (float)w, (float)h, true, m);
                GLX(BindFramebuffer)(GL_FRAMEBUFFER, b.targets[(size_t)ti].fbo);
                glViewport(0, 0, (GLsizei)w, (GLsizei)h);
                glClear(GL_COLOR_BUFFER_BIT);
                GLX(UseProgram)(prog.prog);
                if (prog.u_proj >= 0)
                    GLX(UniformMatrix4fv)(prog.u_proj, 1, GL_FALSE, m);
            };

            int result = -1;

            if (fx.kind == EffectKind::Blur || fx.kind == EffectKind::Shadow)
            {
                const Program* blur = effect_program(EffectKind::Blur);
                if (!blur || !blur->prog)
                {
                    glEnable(GL_BLEND);
                    glEnable(GL_SCISSOR_TEST);
                    continue;
                }

                // Wider than a few pixels, a blur is run at half resolution:
                // a quarter of the pixels and half the taps, and nothing a
                // Gaussian that wide would show. The first pass reads the
                // full-size layer between texels, which averages each 2 x 2
                // block on the way down -- correct, because it is
                // premultiplied.
                const bool  half = fx.radius >= 4.0f;
                const int   bw   = half ? (tw + 1) / 2 : tw;
                const int   bh   = half ? (th + 1) / 2 : th;
                const float k    = half ? 2.0f : 1.0f;

                const int across = take_target(bw, bh);
                const int down   = across >= 0 ? take_target(bw, bh) : -1;
                if (down < 0)
                {
                    glEnable(GL_BLEND);
                    glEnable(GL_SCISSOR_TEST);
                    continue;
                }

                EffectParams b1 = fx;
                b1.kind   = EffectKind::Blur;
                b1.radius = fx.radius / k;

                into(across, *blur);
                glBindTexture(GL_TEXTURE_2D, b.targets[(size_t)si].tex);
                set_effect_uniforms(*blur, b1, bw, bh, k / (float)tw, 0.0f);
                draw_fx_quad(b, bw, bh);

                into(down, *blur);
                glBindTexture(GL_TEXTURE_2D, b.targets[(size_t)across].tex);
                set_effect_uniforms(*blur, b1, bw, bh, 0.0f, 1.0f / (float)bh);
                draw_fx_quad(b, bw, bh);

                if (fx.kind == EffectKind::Blur)
                {
                    // Drawn back as it is: the linear filter scales a half-size
                    // blur up smoothly.
                    result = down;
                }
                else
                {
                    // The shadow, full size, from the blurred alpha; then the
                    // layer itself over it, premultiplied onto premultiplied.
                    const int out = take_target(tw, th);
                    if (out < 0)
                    {
                        glEnable(GL_BLEND);
                        glEnable(GL_SCISSOR_TEST);
                        continue;
                    }
                    into(out, *pr);
                    glBindTexture(GL_TEXTURE_2D, b.targets[(size_t)down].tex);
                    set_effect_uniforms(*pr, fx, tw, th, 0.0f, 0.0f);
                    draw_fx_quad(b, tw, th);

                    glEnable(GL_BLEND);
                    float m[16];
                    ortho(0.0f, 0.0f, (float)tw, (float)th, true, m);
                    GLX(UseProgram)(b.program);
                    GLX(Uniform1i)(b.u_tex, 0);
                    GLX(Uniform1f)(b.u_premul, 1.0f);
                    GLX(UniformMatrix4fv)(b.u_proj, 1, GL_FALSE, m);
                    glBindTexture(GL_TEXTURE_2D, b.targets[(size_t)si].tex);
                    draw_fx_quad(b, tw, th);
                    glDisable(GL_BLEND);

                    result = out;
                }
            }
            else
            {
                const int out = take_target(tw, th);
                if (out < 0)
                {
                    glEnable(GL_BLEND);
                    glEnable(GL_SCISSOR_TEST);
                    continue;
                }
                into(out, *pr);
                glBindTexture(GL_TEXTURE_2D, b.targets[(size_t)si].tex);
                set_effect_uniforms(*pr, fx, tw, th, 0.0f, 0.0f);
                draw_fx_quad(b, tw, th);
                result = out;
            }

            made[(size_t)cmd.tex_pass] = result;
            glEnable(GL_BLEND);
            glEnable(GL_SCISSOR_TEST);
        }
'''
if NL == CR:
    NEW = NEW.replace(chr(10), CR)
s = s[:start] + NEW + s[start + close:]
io.open(p, 'w', encoding='utf-8', newline='').write(s)
print('effect loop replaced')
