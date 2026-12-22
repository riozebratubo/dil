"""The graphics work (C4/C5) in the four backends: a ShaderEffect's sixteen floats
from DrawList::customs(), its extra textures bound at the effect pass (GL units
1..3, D3D11 t1..t3, Vulkan bindings 3..5, Metal [[texture(3..5)]]), and the
layer cache key following what it samples."""
import pathlib
import sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
from patchlib import patch  # noqa: E402

# ------------------------------------------------------------------ shared helper
patch('dil/render/dil_draw.h', [
("""// A run of indices sharing a clip rectangle, a texture and a pass.
struct DrawCmd
{""", """// A layer's cache key, for what a ShaderEffect samples: the
// keys of the layers its CustomEffect names, so a change in one is a change in
// the effect's result. `key_of` gives a pass's key already worked out (a
// detached layer is deeper, so it is).
template <class KeyOf>
uint64_t custom_effect_key(const struct CustomEffect& ce, int (*pass_of)(const void*, const void*),
                           const void* dl, KeyOf key_of);

// A run of indices sharing a clip rectangle, a texture and a pass.
struct DrawCmd
{"""),
])
# (the template above is not needed after all: each backend mixes inline)
patch('dil/render/dil_draw.h', [
("""// A layer's cache key, for what a ShaderEffect samples: the
// keys of the layers its CustomEffect names, so a change in one is a change in
// the effect's result. `key_of` gives a pass's key already worked out (a
// detached layer is deeper, so it is).
template <class KeyOf>
uint64_t custom_effect_key(const struct CustomEffect& ce, int (*pass_of)(const void*, const void*),
                           const void* dl, KeyOf key_of);

""", ""),
])

KEY_GL = ("""                if (fx.kind == EffectKind::Custom)
                {
                    const char* src = dl.shader(fx.program);
                    if (src)
                        mix(h, src, strlen(src));
                    mix(h, fx.uniforms, sizeof(fx.uniforms));
                }""", """                if (fx.kind == EffectKind::Custom)
                {
                    const char* src = dl.shader(fx.program);
                    if (src)
                        mix(h, src, strlen(src));
                    // Its numbers, its textures, and the keys of the layers it
                    // samples: deeper, so already worked out.
                    if (fx.custom >= 0 && (size_t)fx.custom < dl.customs().size())
                    {
                        const CustomEffect& ce = dl.customs()[(size_t)fx.custom];
                        mix(h, ce.u, sizeof ce.u);
                        mix(h, ce.tex, sizeof ce.tex);
                        mix_i(h, ce.mesh_w); mix_i(h, ce.mesh_h);
                        if (ce.vertex >= 0 && dl.shader(ce.vertex))
                            mix(h, dl.shader(ce.vertex), strlen(dl.shader(ce.vertex)));
                        for (const void* k : ce.key)
                        {
                            const int sp = k ? dl.pass_of(k) : -1;
                            if (sp > 0 && (size_t)sp < key.size())
                                mix(h, &key[(size_t)sp], sizeof(uint64_t));
                        }
                    }
                }""")

# ------------------------------------------------------------------ GL
patch('dil/render/dil_gl.cpp', [
KEY_GL,
("""    GLint  u_tex1   = -1;   // a variant's second texture (the backdrop, G4b)
};""", """    GLint  u_tex1   = -1;   // a variant's second texture (the backdrop, G4b); a ShaderEffect's first own
    GLint  u_tex2   = -1;   // a ShaderEffect's own samplers 2 and 3
    GLint  u_tex3   = -1;
};"""),
("""    out.u_tex1   = GLX(GetUniformLocation)(p, "uTex1");""", """    out.u_tex1   = GLX(GetUniformLocation)(p, "uTex1");
    out.u_tex2   = GLX(GetUniformLocation)(p, "uTex2");
    out.u_tex3   = GLX(GetUniformLocation)(p, "uTex3");"""),
("""const char* kCustomPrelude =
    "uniform sampler2D uTex;\\n"
    "uniform highp float uU[8];\\n"
    "in highp vec2 vUV;\\n"
    "in lowp  vec4 vCol;\\n"
    "out lowp vec4 fColor;\\n"
    "#define source uTex\\n"
    "#define dil_TexCoord0 vUV\\n"
    "#define u0 uU[0]\\n"
    "#define u1 uU[1]\\n"
    "#define u2 uU[2]\\n"
    "#define u3 uU[3]\\n"
    "#define u4 uU[4]\\n"
    "#define u5 uU[5]\\n"
    "#define u6 uU[6]\\n"
    "#define u7 uU[7]\\n";""", """// Sixteen floats as four vec4s: u0..u7 are the first eight, and
// a shader's own uniforms are #defines onto them that dilc writes at the top of
// its text, as its own samplers are onto uTex1..3.
const char* kCustomPrelude =
    "uniform sampler2D uTex;\\n"
    "uniform sampler2D uTex1;\\n"
    "uniform sampler2D uTex2;\\n"
    "uniform sampler2D uTex3;\\n"
    "uniform highp vec4 uU[4];\\n"
    "in highp vec2 vUV;\\n"
    "in lowp  vec4 vCol;\\n"
    "out lowp vec4 fColor;\\n"
    "#define source uTex\\n"
    "#define dil_TexCoord0 vUV\\n"
    "#define u0 (uU[0].x)\\n"
    "#define u1 (uU[0].y)\\n"
    "#define u2 (uU[0].z)\\n"
    "#define u3 (uU[0].w)\\n"
    "#define u4 (uU[1].x)\\n"
    "#define u5 (uU[1].y)\\n"
    "#define u6 (uU[1].z)\\n"
    "#define u7 (uU[1].w)\\n";"""),
("""void set_effect_uniforms(const Program& pr, const EffectParams& fx, int w, int h,
                         float step_x, float step_y)
{
    if (pr.u_tex >= 0)    GLX(Uniform1i)(pr.u_tex, 0);""", """void set_effect_uniforms(const Program& pr, const EffectParams& fx, int w, int h,
                         float step_x, float step_y, const CustomEffect* ce = nullptr)
{
    if (pr.u_tex >= 0)    GLX(Uniform1i)(pr.u_tex, 0);
    if (pr.u_tex1 >= 0)   GLX(Uniform1i)(pr.u_tex1, 1);
    if (pr.u_tex2 >= 0)   GLX(Uniform1i)(pr.u_tex2, 2);
    if (pr.u_tex3 >= 0)   GLX(Uniform1i)(pr.u_tex3, 3);"""),
("""    if (pr.u_u >= 0)
    {
        float u[8] = {};
        for (int k = 0; k < fx.uniform_count && k < 8; ++k)
            u[k] = fx.uniforms[k];
        GLX(Uniform1fv)(pr.u_u, 8, u);
    }""", """    if (pr.u_u >= 0)
    {
        float u[16] = {};
        if (ce)
            memcpy(u, ce->u, sizeof u);
        GLX(Uniform4fv)(pr.u_u, 4, u);
    }"""),
("""                into(out, *pr);
                glBindTexture(GL_TEXTURE_2D, b.targets[(size_t)si].tex);
                set_effect_uniforms(*pr, fx, tw, th, 0.0f, 0.0f);
                draw_fx_quad(b, tw, th);
                result = out;""", """                into(out, *pr);
                // A ShaderEffect's numbers and its own textures (the graphics work
                // C5): an Image's picture, or the layer its item was drawn
                // into, on units 1..3; white where there is none.
                const CustomEffect* ce = fx.kind == EffectKind::Custom && fx.custom >= 0 &&
                                                 (size_t)fx.custom < dl.customs().size()
                                             ? &dl.customs()[(size_t)fx.custom] : nullptr;
                if (ce)
                    for (int k = 0; k < 3; ++k)
                    {
                        GLuint t = b.white;
                        if (ce->tex[k])
                            t = (GLuint)ce->tex[k];
                        else if (ce->key[k])
                        {
                            const int sp = dl.pass_of(ce->key[k]);
                            if (sp > 0 && (size_t)sp < made.size() && made[(size_t)sp] >= 0)
                                t = b.targets[(size_t)made[(size_t)sp]].tex;
                        }
                        GLX(ActiveTexture)(GL_TEXTURE0 + 1 + k);
                        glBindTexture(GL_TEXTURE_2D, t);
                    }
                GLX(ActiveTexture)(GL_TEXTURE0);
                glBindTexture(GL_TEXTURE_2D, b.targets[(size_t)si].tex);
                set_effect_uniforms(*pr, fx, tw, th, 0.0f, 0.0f, ce);
                draw_fx_quad(b, tw, th);
                result = out;"""),
])

# ------------------------------------------------------------------ D3D11
patch('dil/render/dil_d3d11.hlsl', [
("""    float4 uU[2];        // a ShaderEffect's eight numbers""",
 """    float4 uU[4];        // a ShaderEffect's sixteen numbers (u0..u7 the first eight)"""),
])
patch('dil/render/dil_d3d11.cpp', [
(KEY_GL[0].replace("mix(h, fx.uniforms, sizeof(fx.uniforms));", "mix(h, fx.uniforms, sizeof(fx.uniforms));"), KEY_GL[1]),
("""    float offset[4];
    float u[8];
    float p[16];   // a shader variant's uP0..uP3""", """    float offset[4];
    float u[16];   // a ShaderEffect's sixteen numbers
    float p[16];   // a shader variant's uP0..uP3"""),
("""void set_consts(const float proj[4], float premul, float r8, const EffectParams* fx, int w, int h, float step_x,
                float step_y, const VariantParams* vp = nullptr)
{""", """void set_consts(const float proj[4], float premul, float r8, const EffectParams* fx, int w, int h, float step_x,
                float step_y, const VariantParams* vp = nullptr, const CustomEffect* ce = nullptr)
{"""),
("""        for (int k = 0; k < fx->uniform_count && k < 8; ++k)
            c.u[k] = fx->uniforms[k];""", """        if (ce)
            memcpy(c.u, ce->u, sizeof c.u);"""),
("""            auto into = [&](int ti, ID3D11PixelShader* ps) {
                const int w = b.targets[(size_t)ti].w;
                const int h = b.targets[(size_t)ti].h;
                float m[4];
                proj_of(0.0f, 0.0f, (float)w, (float)h, m);
                set_target(b.targets[(size_t)ti].rtv.Get());
                clear(b.targets[(size_t)ti].rtv.Get(), 0, 0, 0, 0);
                set_viewport(w, h);
                full_scissor(w, h);
                cx->PSSetShader(ps, nullptr, 0);
                set_consts(m, 0.0f, 0.0f, &fx, w, h, 0.0f, 0.0f);
            };""", """            // A ShaderEffect's numbers and own textures.
            const CustomEffect* ce = fx.kind == EffectKind::Custom && fx.custom >= 0 &&
                                             (size_t)fx.custom < dl.customs().size()
                                         ? &dl.customs()[(size_t)fx.custom] : nullptr;
            auto into = [&](int ti, ID3D11PixelShader* ps) {
                const int w = b.targets[(size_t)ti].w;
                const int h = b.targets[(size_t)ti].h;
                float m[4];
                proj_of(0.0f, 0.0f, (float)w, (float)h, m);
                set_target(b.targets[(size_t)ti].rtv.Get());
                clear(b.targets[(size_t)ti].rtv.Get(), 0, 0, 0, 0);
                set_viewport(w, h);
                full_scissor(w, h);
                cx->PSSetShader(ps, nullptr, 0);
                set_consts(m, 0.0f, 0.0f, &fx, w, h, 0.0f, 0.0f, nullptr, ce);
            };"""),
("""                into(out, pr);
                bind_texture(b.targets[(size_t)si].srv.Get());
                draw_fx_quad(tw, th);
                result = out;""", """                into(out, pr);
                bind_texture(b.targets[(size_t)si].srv.Get());
                // Its own textures at t1..t3: an Image's picture, or the layer
                // its item was drawn into; white where there is none.
                if (ce)
                {
                    ID3D11ShaderResourceView* ex[3] = {};
                    for (int k = 0; k < 3; ++k)
                    {
                        ex[k] = b.white.Get();
                        if (ce->tex[k] && ce->tex[k] <= b.textures.size() && b.textures[ce->tex[k] - 1].srv)
                            ex[k] = b.textures[ce->tex[k] - 1].srv.Get();
                        else if (ce->key[k])
                        {
                            const int sp = dl.pass_of(ce->key[k]);
                            if (sp > 0 && (size_t)sp < made.size() && made[(size_t)sp] >= 0)
                                ex[k] = b.targets[(size_t)made[(size_t)sp]].srv.Get();
                        }
                    }
                    cx->PSSetShaderResources(1, 3, ex);
                }
                draw_fx_quad(tw, th);
                if (ce)
                {
                    ID3D11ShaderResourceView* none[3] = {};
                    cx->PSSetShaderResources(1, 3, none);
                }
                result = out;"""),
])

# ------------------------------------------------------------------ Vulkan
patch('dil/render/dil_vulkan.cpp', [
(KEY_GL[0].replace("mix(h, fx.uniforms, sizeof(fx.uniforms));", "mix(h, fx.uniforms, sizeof fx.uniforms);").replace(
    """                if (fx.kind == EffectKind::Custom)
                {
                    const char* src = dl.shader(fx.program);
                    if (src)
                        mix(h, src, strlen(src));""", """                if (fx.kind == EffectKind::Custom)
                {
                    const char* src = dl.shader(fx.program);
                    if (src)
                        mix(h, src, strlen(src));"""),
 KEY_GL[1]),
("""    VkDescriptorSetLayoutBinding b[4]{};
    b[0] = { 0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr };
    b[1] = { 1, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr };
    b[2] = { 2, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 1, VK_SHADER_STAGE_VERTEX_BIT, nullptr };
    // A second texture, written only into the sets of the draws that read one (a
    // blend mode's backdrop); no other pipeline uses it, so the rest leave it unwritten.
    b[3] = { 3, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr };
    VkDescriptorSetLayoutCreateInfo li{};
    li.sType        = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    li.bindingCount = 4;""", """    VkDescriptorSetLayoutBinding b[6]{};
    b[0] = { 0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr };
    b[1] = { 1, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr };
    b[2] = { 2, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 1, VK_SHADER_STAGE_VERTEX_BIT, nullptr };
    // More textures, written only into the sets of the draws that read them -- a blend mode's
    // backdrop, a ShaderEffect's own samplers (C5) -- and statically used by no
    // other pipeline, so the rest leave them unwritten.
    b[3] = { 3, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr };
    b[4] = { 4, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr };
    b[5] = { 5, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr };
    VkDescriptorSetLayoutCreateInfo li{};
    li.sType        = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    li.bindingCount = 6;"""),
("""            VkDescriptorPoolSize sizes[2] = { { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 2048 },""",
 """            VkDescriptorPoolSize sizes[2] = { { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 4096 },"""),
("""// A ShaderEffect's block: { vec4 u[2]; float dil_Opacity; }.
FragBlock custom_block(const EffectParams& fx)
{
    FragBlock b;
    memset(b.d, 0, sizeof b.d);
    float u[8] = {};
    for (int k = 0; k < fx.uniform_count && k < 8; ++k)
        u[k] = fx.uniforms[k];
    memcpy(b.d, u, sizeof u);
    const float opacity = 1.0f;
    memcpy(b.d + 32, &opacity, 4);
    return b;
}""", """// A ShaderEffect's block: { vec4 u[4]; float dil_Opacity; } (sixteen floats).
FragBlock custom_block(const CustomEffect* ce)
{
    FragBlock b;
    memset(b.d, 0, sizeof b.d);
    if (ce)
        memcpy(b.d, ce->u, sizeof ce->u);
    const float opacity = 1.0f;
    memcpy(b.d + 64, &opacity, 4);
    return b;
}"""),
("""                const FragBlock fb = fx.kind == EffectKind::Custom ? custom_block(fx) : frag_block(&fx, tw, th, 0.0f, 0.0f, false);
                into(out, pr->blend_off, c.targets[(size_t)si].t, fb);
                end_pass(rec);
                result = out;""", """                const CustomEffect* ce = fx.kind == EffectKind::Custom && fx.custom >= 0 &&
                                                 (size_t)fx.custom < dl.customs().size()
                                             ? &dl.customs()[(size_t)fx.custom] : nullptr;
                const FragBlock fb = fx.kind == EffectKind::Custom ? custom_block(ce) : frag_block(&fx, tw, th, 0.0f, 0.0f, false);
                const bool extras = ce && (ce->tex[0] || ce->tex[1] || ce->tex[2] || ce->key[0] || ce->key[1] || ce->key[2]);
                VkDescriptorSet set = VK_NULL_HANDLE;
                VkDescriptorPool pool = VK_NULL_HANDLE;
                if (extras && alloc_set(set, pool))
                {
                    // A ShaderEffect's own textures at bindings 3..5 of a set of this
                    // frame's: an Image's picture, or the layer its item was drawn into; white where none.
                    c.frame_sets.push_back({ set, pool });
                    fill_set(set, c.targets[(size_t)si].t.view, c.sampler);
                    VkDescriptorImageInfo ii[3];
                    VkWriteDescriptorSet  wr[3]{};
                    for (int k = 0; k < 3; ++k)
                    {
                        VkImageView view = c.white.view;
                        if (const Tex* t = ce->tex[k] ? tex_of(ce->tex[k]) : nullptr)
                            view = t->view;
                        else if (ce->key[k])
                        {
                            const int sp = dl.pass_of(ce->key[k]);
                            if (sp > 0 && (size_t)sp < made.size() && made[(size_t)sp] >= 0)
                                view = c.targets[(size_t)made[(size_t)sp]].t.view;
                        }
                        ii[k] = { c.sampler, view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
                        wr[k].sType           = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
                        wr[k].dstSet          = set;
                        wr[k].dstBinding      = (uint32_t)(3 + k);
                        wr[k].descriptorCount = 1;
                        wr[k].descriptorType  = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
                        wr[k].pImageInfo      = &ii[k];
                    }
                    VKT(vkUpdateDescriptorSets)(c.dev, 3, wr, 0, nullptr);
                    const int w = c.targets[(size_t)out].t.w, h = c.targets[(size_t)out].t.h;
                    float m[16];
                    ortho(0.0f, 0.0f, (float)w, (float)h, m);
                    begin_pass(rec, c.targets[(size_t)out].fb, c.rp_layer, w, h, transparent);
                    use_pipe(rec, pr->blend_off);
                    const uint32_t offs[2] = { ubo_block(fb.d, sizeof fb.d), ubo_block(m, sizeof m) };
                    VKT(vkCmdBindDescriptorSets)(rec.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, c.pl, 0, 1, &set, 2, offs);
                    draw_fx_quad(rec, w, h);
                }
                else
                    into(out, pr->blend_off, c.targets[(size_t)si].t, fb);
                end_pass(rec);
                result = out;"""),
])

# ------------------------------------------------------------------ Metal
patch('dil/render/dil_metal.mm', [
(KEY_GL[0].replace("mix(h, fx.uniforms, sizeof(fx.uniforms));", "mix(h, fx.uniforms, sizeof fx.uniforms);"), KEY_GL[1]),
("""// A ShaderEffect's block, DilEffectU: { float4 u[2]; float dil_Opacity; } (48 bytes).
FragBlock custom_block(const EffectParams& fx)
{
    FragBlock b;
    memset(b.d, 0, sizeof b.d);
    float u[8] = {};
    for (int k = 0; k < fx.uniform_count && k < 8; ++k)
        u[k] = fx.uniforms[k];
    memcpy(b.d, u, sizeof u);
    const float opacity = 1.0f;
    memcpy(b.d + 32, &opacity, 4);
    return b;
}""", """// A ShaderEffect's block, DilEffectU: { float4 u[4]; float dil_Opacity; } (80 bytes).
FragBlock custom_block(const CustomEffect* ce)
{
    FragBlock b;
    memset(b.d, 0, sizeof b.d);
    if (ce)
        memcpy(b.d, ce->u, sizeof ce->u);
    const float opacity = 1.0f;
    memcpy(b.d + 64, &opacity, 4);
    return b;
}"""),
("""                const FragBlock fb = fx.kind == EffectKind::Custom ? custom_block(fx) : frag_block(&fx, tw, th, 0.0f, 0.0f, false);
                const bool drew = into(out, pr->blend_off, c.targets[(size_t)si].t.tex, fb);""",
 """                const CustomEffect* ce = fx.kind == EffectKind::Custom && fx.custom >= 0 &&
                                                 (size_t)fx.custom < dl.customs().size()
                                             ? &dl.customs()[(size_t)fx.custom] : nullptr;
                const FragBlock fb = fx.kind == EffectKind::Custom ? custom_block(ce) : frag_block(&fx, tw, th, 0.0f, 0.0f, false);
                // A ShaderEffect's own textures at [[texture(3..5)]], set before the
                // pass draws: into() opens a new encoder, so they are set through a hook it calls.
                extra_textures = ce;
                extra_made     = &made;
                extra_dl       = &dl;
                const bool drew = into(out, pr->blend_off, c.targets[(size_t)si].t.tex, fb);
                extra_textures = nullptr;"""),
("""                [rec.enc setFragmentTexture:src atIndex:0];
                draw_fx_quad(rec, w, h);
                return true;
            };""", """                [rec.enc setFragmentTexture:src atIndex:0];
                if (extra_textures)
                    for (int k = 0; k < 3; ++k)
                    {
                        id<MTLTexture> t = c.white.tex;
                        if (const Tex* tt = extra_textures->tex[k] ? tex_of(extra_textures->tex[k]) : nullptr)
                            t = tt->tex;
                        else if (extra_textures->key[k])
                        {
                            const int sp = extra_dl->pass_of(extra_textures->key[k]);
                            if (sp > 0 && (size_t)sp < extra_made->size() && (*extra_made)[(size_t)sp] >= 0)
                                t = c.targets[(size_t)(*extra_made)[(size_t)sp]].t.tex;
                        }
                        [rec.enc setFragmentTexture:t atIndex:(NSUInteger)(3 + k)];
                        [rec.enc setFragmentSamplerState:c.sampler atIndex:(NSUInteger)(3 + k)];
                    }
                draw_fx_quad(rec, w, h);
                return true;
            };"""),
("""            auto into = [&](int ti, id<MTLRenderPipelineState> pipe, id<MTLTexture> src, const FragBlock& fb) {""",
 """            const CustomEffect*     extra_textures = nullptr;   // a ShaderEffect's own, for into()
            const std::vector<int>* extra_made     = nullptr;
            const DrawList*         extra_dl       = nullptr;
            auto into = [&](int ti, id<MTLRenderPipelineState> pipe, id<MTLTexture> src, const FragBlock& fb) {"""),
])
print('ok')
