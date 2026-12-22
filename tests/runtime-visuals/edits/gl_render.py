import io

p = 'dil/render/dil_gl.cpp'
s = io.open(p, encoding='utf-8', newline='').read()

HEAD = 'void render(const DrawList& dl, int fb_w, int fb_h)'
i = s.index(HEAD)
j = s.index('} // namespace gpu', i)
CR = chr(13) + chr(10)
NL = CR if CR in s else chr(10)

NEW = r'''namespace {

// An orthographic projection over a rectangle of framebuffer pixels, with the
// origin at its top-left corner. Drawing into a layer's texture uses the layer's
// box, so the vertices need no adjusting: they are already in these coordinates.
void ortho(float x0, float y0, float x1, float y1, bool flip_y, float out[16])
{
    const float L = x0, R = x1;
    const float T = flip_y ? y1 : y0;
    const float B = flip_y ? y0 : y1;
    const float m[16] = {
        2.0f / (R - L), 0.0f,           0.0f, 0.0f,
        0.0f,           2.0f / (T - B), 0.0f, 0.0f,
        0.0f,           0.0f,          -1.0f, 0.0f,
        (R + L) / (L - R), (T + B) / (B - T), 0.0f, 1.0f,
    };
    for (int k = 0; k < 16; ++k)
        out[k] = m[k];
}

// The quad an effect pass is drawn with: the whole of a target, in its own
// coordinates, sampling the whole of another.
struct FxVert
{
    float x, y, u, v;
};

void draw_fx_quad(Backend& b, int w, int h)
{
    const FxVert q[6] = {
        { 0.0f,      0.0f,      0.0f, 0.0f },
        { (float)w,  0.0f,      1.0f, 0.0f },
        { (float)w,  (float)h,  1.0f, 1.0f },
        { (float)w,  (float)h,  1.0f, 1.0f },
        { 0.0f,      (float)h,  0.0f, 1.0f },
        { 0.0f,      0.0f,      0.0f, 0.0f },
    };

    GLX(BindVertexArray)(b.fx_vao);
    GLX(BindBuffer)(GL_ARRAY_BUFFER, b.fx_vbo);
    GLX(BufferData)(GL_ARRAY_BUFFER, (GLsizeiptr)sizeof(q), q, GL_STREAM_DRAW);
    GLX(EnableVertexAttribArray)(0);
    GLX(EnableVertexAttribArray)(1);
    GLX(DisableVertexAttribArray)(2);
    GLX(VertexAttribPointer)(0, 2, GL_FLOAT, GL_FALSE, (GLsizei)sizeof(FxVert),
                             (const void*)0);
    GLX(VertexAttribPointer)(1, 2, GL_FLOAT, GL_FALSE, (GLsizei)sizeof(FxVert),
                             (const void*)(sizeof(float) * 2));
    // No colour attribute: the effect passes are not tinted, and a disabled
    // attribute reads as the constant below.
    GLX(VertexAttrib4f)(2, 1.0f, 1.0f, 1.0f, 1.0f);
    glDrawArrays(GL_TRIANGLES, 0, 6);
}

void set_effect_uniforms(const Program& pr, const EffectParams& fx, int w, int h,
                         float step_x, float step_y)
{
    if (pr.u_tex >= 0)    GLX(Uniform1i)(pr.u_tex, 0);
    if (pr.u_step >= 0)   GLX(Uniform2f)(pr.u_step, step_x, step_y);
    if (pr.u_radius >= 0) GLX(Uniform1f)(pr.u_radius, fx.radius);
    if (pr.u_amount >= 0) GLX(Uniform1f)(pr.u_amount, fx.amount);
    if (pr.u_color >= 0)
    {
        const float r = (float)(fx.color        & 0xFFu) / 255.0f;
        const float g = (float)((fx.color >> 8) & 0xFFu) / 255.0f;
        const float bl= (float)((fx.color >> 16)& 0xFFu) / 255.0f;
        const float a = (float)((fx.color >> 24)& 0xFFu) / 255.0f;
        GLX(Uniform4f)(pr.u_color, r, g, bl, a);
    }
    if (pr.u_offset >= 0)
        GLX(Uniform2f)(pr.u_offset,
                       w > 0 ? fx.offset_x / (float)w : 0.0f,
                       h > 0 ? fx.offset_y / (float)h : 0.0f);
    if (pr.u_u >= 0)
    {
        float u[8] = {};
        for (int k = 0; k < fx.uniform_count && k < 8; ++k)
            u[k] = fx.uniforms[k];
        GLX(Uniform1fv)(pr.u_u, 8, u);
    }
}

} // namespace

void render(const DrawList& dl, int fb_w, int fb_h)
{
    Backend& b = be();
    if (!b.ready || fb_w <= 0 || fb_h <= 0)
        return;
    if (dl.indices().empty())
        return;

    //-- what ImGui will expect to find again --------------------------------
    GLint last_program = 0, last_texture = 0, last_active = 0;
    GLint last_array_buffer = 0, last_vao = 0, last_fbo = 0;
    GLint last_viewport[4] = { 0, 0, 0, 0 }, last_scissor[4] = { 0, 0, 0, 0 };
    GLint last_blend_src_rgb = 0, last_blend_dst_rgb = 0;
    GLint last_blend_src_alpha = 0, last_blend_dst_alpha = 0;
    GLint last_blend_eq_rgb = 0, last_blend_eq_alpha = 0;
    glGetIntegerv(GL_ACTIVE_TEXTURE, &last_active);
    glGetIntegerv(GL_CURRENT_PROGRAM, &last_program);
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &last_texture);
    glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &last_array_buffer);
    glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &last_vao);
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &last_fbo);
    glGetIntegerv(GL_VIEWPORT, last_viewport);
    glGetIntegerv(GL_SCISSOR_BOX, last_scissor);
    glGetIntegerv(GL_BLEND_SRC_RGB, &last_blend_src_rgb);
    glGetIntegerv(GL_BLEND_DST_RGB, &last_blend_dst_rgb);
    glGetIntegerv(GL_BLEND_SRC_ALPHA, &last_blend_src_alpha);
    glGetIntegerv(GL_BLEND_DST_ALPHA, &last_blend_dst_alpha);
    glGetIntegerv(GL_BLEND_EQUATION_RGB, &last_blend_eq_rgb);
    glGetIntegerv(GL_BLEND_EQUATION_ALPHA, &last_blend_eq_alpha);
    const GLboolean was_blend   = glIsEnabled(GL_BLEND);
    const GLboolean was_cull    = glIsEnabled(GL_CULL_FACE);
    const GLboolean was_depth   = glIsEnabled(GL_DEPTH_TEST);
    const GLboolean was_stencil = glIsEnabled(GL_STENCIL_TEST);
    const GLboolean was_scissor = glIsEnabled(GL_SCISSOR_TEST);

    //-- state ---------------------------------------------------------------
    glEnable(GL_BLEND);
    GLX(BlendEquation)(GL_FUNC_ADD);
    GLX(BlendFuncSeparate)(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE,
                           GL_ONE_MINUS_SRC_ALPHA);
    glDisable(GL_CULL_FACE);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_STENCIL_TEST);
    glEnable(GL_SCISSOR_TEST);

    GLX(UseProgram)(b.program);
    GLX(Uniform1i)(b.u_tex, 0);
    GLX(ActiveTexture)(GL_TEXTURE0);

    GLX(BindVertexArray)(b.vao);
    GLX(BindBuffer)(GL_ARRAY_BUFFER, b.vbo);
    GLX(BindBuffer)(GL_ELEMENT_ARRAY_BUFFER, b.ibo);
    GLX(EnableVertexAttribArray)(0);
    GLX(EnableVertexAttribArray)(1);
    GLX(EnableVertexAttribArray)(2);
    GLX(VertexAttribPointer)(0, 2, GL_FLOAT, GL_FALSE, (GLsizei)sizeof(DrawVert),
                             (const void*)offsetof(DrawVert, pos));
    GLX(VertexAttribPointer)(1, 2, GL_FLOAT, GL_FALSE, (GLsizei)sizeof(DrawVert),
                             (const void*)offsetof(DrawVert, uv));
    GLX(VertexAttribPointer)(2, 4, GL_UNSIGNED_BYTE, GL_TRUE, (GLsizei)sizeof(DrawVert),
                             (const void*)offsetof(DrawVert, col));

    GLX(BufferData)(GL_ARRAY_BUFFER,
                    (GLsizeiptr)(dl.vertices().size() * sizeof(DrawVert)),
                    dl.vertices().data(), GL_STREAM_DRAW);
    GLX(BufferData)(GL_ELEMENT_ARRAY_BUFFER,
                    (GLsizeiptr)(dl.indices().size() * sizeof(DrawIdx)),
                    dl.indices().data(), GL_STREAM_DRAW);

    //-- the passes ----------------------------------------------------------
    //
    // A layer has to be drawn before the command that draws it back, and that
    // command is in the pass above it: deepest first does it, and passes at the
    // same depth cannot see each other.
    const std::vector<DrawPass>& passes = dl.passes();
    free_targets();

    std::vector<Target*> made((size_t)passes.size(), nullptr);
    int deepest = 0;
    for (const DrawPass& p : passes)
        deepest = p.depth > deepest ? p.depth : deepest;

    for (int level = deepest; level >= 0; --level)
    {
        for (size_t pi = 0; pi < passes.size(); ++pi)
        {
            const DrawPass& p = passes[pi];
            if (p.depth != level)
                continue;

            int   vw = fb_w, vh = fb_h;
            float proj[16];

            if (pi == 0)
            {
                GLX(BindFramebuffer)(GL_FRAMEBUFFER, (GLuint)last_fbo);
                ortho(0.0f, 0.0f, (float)fb_w, (float)fb_h, false, proj);
            }
            else
            {
                vw = (int)(p.box.x1 - p.box.x0 + 0.5f);
                vh = (int)(p.box.y1 - p.box.y0 + 0.5f);
                Target* t = take_target(vw, vh);
                made[pi] = t;
                if (!t)
                    continue;   // out of memory; the layer simply is not drawn
                GLX(BindFramebuffer)(GL_FRAMEBUFFER, t->fbo);
                // Into the texture with y the other way up, so that sampling it
                // with v running 0 at the bottom gives back the rows in the
                // order they were drawn.
                ortho(p.box.x0, p.box.y0, p.box.x1, p.box.y1, true, proj);
                glViewport(0, 0, (GLsizei)t->w, (GLsizei)t->h);
                glDisable(GL_SCISSOR_TEST);
                glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
                glClear(GL_COLOR_BUFFER_BIT);
                glEnable(GL_SCISSOR_TEST);
            }

            glViewport(0, 0, (GLsizei)vw, (GLsizei)vh);
            GLX(UseProgram)(b.program);
            GLX(Uniform1i)(b.u_tex, 0);
            GLX(UniformMatrix4fv)(b.u_proj, 1, GL_FALSE, proj);
            GLX(BindVertexArray)(b.vao);
            GLX(BindBuffer)(GL_ARRAY_BUFFER, b.vbo);
            GLX(BindBuffer)(GL_ELEMENT_ARRAY_BUFFER, b.ibo);
            GLX(EnableVertexAttribArray)(2);

            for (const DrawCmd& cmd : dl.commands())
            {
                if ((size_t)cmd.pass != pi || cmd.elem_count == 0 || cmd.clip.empty())
                    continue;

                // The scissor is in the target's pixels, which for a layer are
                // the box's own.
                const float ox = (pi == 0) ? 0.0f : p.box.x0;
                const float oy = (pi == 0) ? 0.0f : p.box.y0;
                GLint x = (GLint)(cmd.clip.x0 - ox);
                GLint y = (GLint)((float)vh - (cmd.clip.y1 - oy));
                GLint w = (GLint)(cmd.clip.x1 - cmd.clip.x0);
                GLint h = (GLint)(cmd.clip.y1 - cmd.clip.y0);
                if (w <= 0 || h <= 0)
                    continue;
                glScissor(x, y, w, h);

                if (cmd.tex_pass >= 0)
                {
                    // A layer being drawn back. Whatever effect it carries has
                    // already turned its texture into what is wanted, in the
                    // loop below; here it is an ordinary textured quad.
                    Target* src = (size_t)cmd.tex_pass < made.size()
                                      ? made[(size_t)cmd.tex_pass] : nullptr;
                    if (!src)
                        continue;
                    glBindTexture(GL_TEXTURE_2D, src->tex);
                }
                else
                {
                    glBindTexture(GL_TEXTURE_2D, (GLuint)(cmd.tex ? cmd.tex : b.white));
                }

                glDrawElements(GL_TRIANGLES, (GLsizei)cmd.elem_count, GL_UNSIGNED_INT,
                               (const void*)(intptr_t)(cmd.idx_offset * sizeof(DrawIdx)));
            }
        }

        // The effects on the layers just finished, applied before the level
        // above draws them back.
        if (level == 0)
            continue;
        for (const DrawCmd& cmd : dl.commands())
        {
            if (cmd.tex_pass < 0 || !cmd.effect.any())
                continue;
            if ((size_t)cmd.tex_pass >= passes.size() ||
                passes[(size_t)cmd.tex_pass].depth != level)
                continue;
            Target* src = made[(size_t)cmd.tex_pass];
            if (!src)
                continue;

            const EffectParams& fx = cmd.effect;
            const Program* pr = fx.kind == EffectKind::Custom
                                    ? custom_program(dl.shader(fx.program))
                                    : effect_program(fx.kind);
            if (!pr || !pr->prog)
                continue;

            glDisable(GL_SCISSOR_TEST);
            GLX(UseProgram)(pr->prog);

            float fxproj[16];
            ortho(0.0f, 0.0f, (float)src->w, (float)src->h, false, fxproj);
            if (pr->u_proj >= 0)
                GLX(UniformMatrix4fv)(pr->u_proj, 1, GL_FALSE, fxproj);
            glViewport(0, 0, (GLsizei)src->w, (GLsizei)src->h);

            // A blur is separable: across into a scratch target, then down and
            // back. A shadow blurs its alpha the same way before compositing.
            const bool two = fx.kind == EffectKind::Blur || fx.kind == EffectKind::Shadow;
            Target* scratch = two ? take_target(src->w, src->h) : nullptr;
            if (two && !scratch)
                continue;

            // Nothing blends here: each pass replaces its target.
            glDisable(GL_BLEND);

            if (two)
            {
                const Program* blur = effect_program(EffectKind::Blur);
                if (!blur || !blur->prog)
                {
                    glEnable(GL_BLEND);
                    continue;
                }
                EffectParams b1 = fx;
                b1.kind = EffectKind::Blur;

                // across
                GLX(UseProgram)(blur->prog);
                if (blur->u_proj >= 0)
                    GLX(UniformMatrix4fv)(blur->u_proj, 1, GL_FALSE, fxproj);
                GLX(BindFramebuffer)(GL_FRAMEBUFFER, scratch->fbo);
                glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
                glClear(GL_COLOR_BUFFER_BIT);
                glBindTexture(GL_TEXTURE_2D, src->tex);
                set_effect_uniforms(*blur, b1, src->w, src->h,
                                    1.0f / (float)src->w, 0.0f);
                draw_fx_quad(b, src->w, src->h);

                // down, back into a second scratch so the source survives for
                // the shadow, which needs the layer as it was.
                Target* down = take_target(src->w, src->h);
                if (!down)
                {
                    glEnable(GL_BLEND);
                    continue;
                }
                GLX(BindFramebuffer)(GL_FRAMEBUFFER, down->fbo);
                glClear(GL_COLOR_BUFFER_BIT);
                glBindTexture(GL_TEXTURE_2D, scratch->tex);
                set_effect_uniforms(*blur, b1, src->w, src->h,
                                    0.0f, 1.0f / (float)src->h);
                draw_fx_quad(b, src->w, src->h);

                if (fx.kind == EffectKind::Blur)
                {
                    // The blurred copy is what gets drawn back.
                    made[(size_t)cmd.tex_pass] = down;
                }
                else
                {
                    // The shadow shader reads the blurred alpha for the cast
                    // and the sharp layer for what stands in front of it, so
                    // the two are composited into a third target.
                    Target* out = take_target(src->w, src->h);
                    if (!out)
                    {
                        glEnable(GL_BLEND);
                        continue;
                    }
                    GLX(BindFramebuffer)(GL_FRAMEBUFFER, out->fbo);
                    glClear(GL_COLOR_BUFFER_BIT);
                    GLX(UseProgram)(pr->prog);
                    if (pr->u_proj >= 0)
                        GLX(UniformMatrix4fv)(pr->u_proj, 1, GL_FALSE, fxproj);
                    // Unit 0 is the sharp layer, unit 1 the blurred one; the
                    // shadow shader samples one texture, so the blurred copy is
                    // drawn first and the sharp one composited over it by the
                    // shader reading both through the same coordinate. Kept to
                    // one sampler by drawing the blur into `out` and then the
                    // layer over it with ordinary blending.
                    glBindTexture(GL_TEXTURE_2D, down->tex);
                    EffectParams sh = fx;
                    set_effect_uniforms(*pr, sh, src->w, src->h, 0.0f, 0.0f);
                    draw_fx_quad(b, src->w, src->h);

                    // The layer itself, over its shadow.
                    glEnable(GL_BLEND);
                    GLX(UseProgram)(b.program);
                    GLX(Uniform1i)(b.u_tex, 0);
                    GLX(UniformMatrix4fv)(b.u_proj, 1, GL_FALSE, fxproj);
                    glBindTexture(GL_TEXTURE_2D, src->tex);
                    draw_fx_quad(b, src->w, src->h);
                    glDisable(GL_BLEND);

                    made[(size_t)cmd.tex_pass] = out;
                }
            }
            else
            {
                Target* out = take_target(src->w, src->h);
                if (!out)
                {
                    glEnable(GL_BLEND);
                    continue;
                }
                GLX(BindFramebuffer)(GL_FRAMEBUFFER, out->fbo);
                glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
                glClear(GL_COLOR_BUFFER_BIT);
                glBindTexture(GL_TEXTURE_2D, src->tex);
                set_effect_uniforms(*pr, fx, src->w, src->h, 0.0f, 0.0f);
                draw_fx_quad(b, src->w, src->h);
                made[(size_t)cmd.tex_pass] = out;
            }

            glEnable(GL_BLEND);
            glEnable(GL_SCISSOR_TEST);
        }
    }

    //-- put it back ---------------------------------------------------------
    GLX(BindFramebuffer)(GL_FRAMEBUFFER, (GLuint)last_fbo);
    GLX(UseProgram)((GLuint)last_program);
    glBindTexture(GL_TEXTURE_2D, (GLuint)last_texture);
    GLX(ActiveTexture)((GLenum)last_active);
    GLX(BindVertexArray)((GLuint)last_vao);
    GLX(BindBuffer)(GL_ARRAY_BUFFER, (GLuint)last_array_buffer);
    GLX(BlendEquationSeparate)((GLenum)last_blend_eq_rgb, (GLenum)last_blend_eq_alpha);
    GLX(BlendFuncSeparate)((GLenum)last_blend_src_rgb, (GLenum)last_blend_dst_rgb,
                           (GLenum)last_blend_src_alpha, (GLenum)last_blend_dst_alpha);
    if (was_blend)   glEnable(GL_BLEND);        else glDisable(GL_BLEND);
    if (was_cull)    glEnable(GL_CULL_FACE);    else glDisable(GL_CULL_FACE);
    if (was_depth)   glEnable(GL_DEPTH_TEST);   else glDisable(GL_DEPTH_TEST);
    if (was_stencil) glEnable(GL_STENCIL_TEST); else glDisable(GL_STENCIL_TEST);
    if (was_scissor) glEnable(GL_SCISSOR_TEST); else glDisable(GL_SCISSOR_TEST);
    glViewport(last_viewport[0], last_viewport[1],
               (GLsizei)last_viewport[2], (GLsizei)last_viewport[3]);
    glScissor(last_scissor[0], last_scissor[1],
              (GLsizei)last_scissor[2], (GLsizei)last_scissor[3]);
}
'''

if NL == CR:
    NEW = NEW.replace(chr(10), CR)
s = s[:i] + NEW + s[j:]
io.open(p, 'w', encoding='utf-8', newline='').write(s)
print('ok')