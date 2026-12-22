import io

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

            float fxproj[16];
            ortho(0.0f, 0.0f, (float)tw, (float)th, false, fxproj);

            glDisable(GL_SCISSOR_TEST);
            glDisable(GL_BLEND);   // each pass replaces its target
            glViewport(0, 0, (GLsizei)tw, (GLsizei)th);
            glClearColor(0.0f, 0.0f, 0.0f, 0.0f);

            // A blur is separable: across into one target, then down into
            // another. A shadow blurs the same way and then composites.
            const bool two = fx.kind == EffectKind::Blur || fx.kind == EffectKind::Shadow;

            if (two)
            {
                const Program* blur = effect_program(EffectKind::Blur);
                const int across = blur && blur->prog ? take_target(tw, th) : -1;
                const int down   = across >= 0 ? take_target(tw, th) : -1;
                if (down < 0)
                {
                    glEnable(GL_BLEND);
                    glEnable(GL_SCISSOR_TEST);
                    continue;
                }

                EffectParams b1 = fx;
                b1.kind = EffectKind::Blur;

                GLX(UseProgram)(blur->prog);
                if (blur->u_proj >= 0)
                    GLX(UniformMatrix4fv)(blur->u_proj, 1, GL_FALSE, fxproj);

                GLX(BindFramebuffer)(GL_FRAMEBUFFER, b.targets[(size_t)across].fbo);
                glClear(GL_COLOR_BUFFER_BIT);
                glBindTexture(GL_TEXTURE_2D, b.targets[(size_t)si].tex);
                set_effect_uniforms(*blur, b1, tw, th, 1.0f / (float)tw, 0.0f);
                draw_fx_quad(b, tw, th);

                GLX(BindFramebuffer)(GL_FRAMEBUFFER, b.targets[(size_t)down].fbo);
                glClear(GL_COLOR_BUFFER_BIT);
                glBindTexture(GL_TEXTURE_2D, b.targets[(size_t)across].tex);
                set_effect_uniforms(*blur, b1, tw, th, 0.0f, 1.0f / (float)th);
                draw_fx_quad(b, tw, th);

                if (fx.kind == EffectKind::Blur)
                {
                    made[(size_t)cmd.tex_pass] = down;
                }
                else
                {
                    // The shadow: the blurred alpha in the shadow's colour,
                    // offset, and then the layer as it was drawn over it.
                    const int out = take_target(tw, th);
                    if (out < 0)
                    {
                        glEnable(GL_BLEND);
                        glEnable(GL_SCISSOR_TEST);
                        continue;
                    }
                    GLX(BindFramebuffer)(GL_FRAMEBUFFER, b.targets[(size_t)out].fbo);
                    glClear(GL_COLOR_BUFFER_BIT);

                    GLX(UseProgram)(pr->prog);
                    if (pr->u_proj >= 0)
                        GLX(UniformMatrix4fv)(pr->u_proj, 1, GL_FALSE, fxproj);
                    glBindTexture(GL_TEXTURE_2D, b.targets[(size_t)down].tex);
                    set_effect_uniforms(*pr, fx, tw, th, 0.0f, 0.0f);
                    draw_fx_quad(b, tw, th);

                    glEnable(GL_BLEND);
                    GLX(UseProgram)(b.program);
                    GLX(Uniform1i)(b.u_tex, 0);
                    GLX(UniformMatrix4fv)(b.u_proj, 1, GL_FALSE, fxproj);
                    glBindTexture(GL_TEXTURE_2D, b.targets[(size_t)si].tex);
                    draw_fx_quad(b, tw, th);
                    glDisable(GL_BLEND);

                    made[(size_t)cmd.tex_pass] = out;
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
                GLX(UseProgram)(pr->prog);
                if (pr->u_proj >= 0)
                    GLX(UniformMatrix4fv)(pr->u_proj, 1, GL_FALSE, fxproj);
                GLX(BindFramebuffer)(GL_FRAMEBUFFER, b.targets[(size_t)out].fbo);
                glClear(GL_COLOR_BUFFER_BIT);
                glBindTexture(GL_TEXTURE_2D, b.targets[(size_t)si].tex);
                set_effect_uniforms(*pr, fx, tw, th, 0.0f, 0.0f);
                draw_fx_quad(b, tw, th);
                made[(size_t)cmd.tex_pass] = out;
            }

            glEnable(GL_BLEND);
            glEnable(GL_SCISSOR_TEST);
        }
'''

p = 'dil/render/dil_gl.cpp'
s = io.open(p, encoding='utf-8', newline='').read()
CR = chr(13) + chr(10)
NL = CR if CR in s else chr(10)

start = s.index('        // The effects on the layers just finished')
end   = s.index('    //-- put it back', start)
# The loop is followed by the closing brace of `for (int level ...)`.
tail  = s[start:end]
close = tail.rindex('    }')
s = s[:start] + (NEW.replace(chr(10), NL) if NL == CR else NEW) + s[start + close:]
io.open(p, 'w', encoding='utf-8', newline='').write(s)
print('ok')
