"""The graphics work in the backends: a ShaderEffect with a vertex stage draws its
effect pass as a grid (GridMesh) through that stage. dil_Vertex is in the
item's dp, (0, 0) at its top-left; dil_Matrix maps dp to clip space for the
pass's target; dil_MultiTexCoord0 runs 0..1 over the grid."""
import pathlib
import sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
from patchlib import patch  # noqa: E402

# ------------------------------------------------------------------ shared
patch('dil/render/dil_draw.h', [
("""    // C6: a vertex stage (an index into the shaders, like `program`) run over
    // a grid of mesh_w x mesh_h cells instead of the one quad.
    int vertex = -1;
    int mesh_w = 1, mesh_h = 1;
};""", """    // C6: a vertex stage (an index into the shaders, like `program`) run over
    // a grid of mesh_w x mesh_h cells instead of the one quad; `dp` is device
    // pixels per dp, which dil_Vertex is in.
    int   vertex = -1;
    int   mesh_w = 1, mesh_h = 1;
    float dp     = 1.0f;
};

// The grid a vertex stage runs over, as triangles: x, y in dp
// over a target w x h pixels, then u, v -- four floats a vertex, six vertices a
// cell.
void effect_mesh(const CustomEffect& ce, int w, int h, std::vector<float>& out);

// `m`, a column-major 4x4 that maps target pixels to clip space, made to map
// dp instead: its first two columns scaled by `dp`.
inline void scale_columns_dp(float m[16], float dp)
{
    for (int k = 0; k < 4; ++k)
    {
        m[k] *= dp;
        m[4 + k] *= dp;
    }
}"""),
])
patch('dil/render/dil_draw.cpp', [
("""bool backdrop_region(Vec2 p0, Vec2 p1, Vec2 p3, int sx0, int sy0, int sx1, int sy1, int tw, int th,
                     BackdropRegion& r)
{""", """void effect_mesh(const CustomEffect& ce, int w, int h, std::vector<float>& out)
{
    const int   mw = ce.mesh_w < 1 ? 1 : ce.mesh_w, mh = ce.mesh_h < 1 ? 1 : ce.mesh_h;
    const float k  = ce.dp > 0.0f ? 1.0f / ce.dp : 1.0f;
    const float W = (float)w * k, H = (float)h * k;
    out.clear();
    out.reserve((size_t)mw * (size_t)mh * 24);
    auto put = [&](int i, int j) {
        const float u = (float)i / (float)mw, v = (float)j / (float)mh;
        out.push_back(u * W);
        out.push_back(v * H);
        out.push_back(u);
        out.push_back(v);
    };
    for (int j = 0; j < mh; ++j)
        for (int i = 0; i < mw; ++i)
        {
            put(i, j); put(i + 1, j); put(i + 1, j + 1);
            put(i + 1, j + 1); put(i, j + 1); put(i, j);
        }
}

bool backdrop_region(Vec2 p0, Vec2 p1, Vec2 p3, int sx0, int sy0, int sx1, int sy1, int tw, int th,
                     BackdropRegion& r)
{"""),
])
patch('dil/runtime/dil.cpp', [
("""            // C6: its vertex stage over the mesh.
            if (!sh.vertex.empty())
            {""", """            // C6: its vertex stage over the mesh.
            ce.dp = c.scale;
            if (!sh.vertex.empty())
            {"""),
])

# ------------------------------------------------------------------ GL
patch('dil/render/dil_gl.cpp', [
("""    GLint  u_tex2   = -1;   // a ShaderEffect's own samplers 2 and 3
    GLint  u_tex3   = -1;
};""", """    GLint  u_tex2   = -1;   // a ShaderEffect's own samplers 2 and 3
    GLint  u_tex3   = -1;
    GLint  u_mat    = -1;   // a ShaderEffect's vertex stage's dil_Matrix
};"""),
("""    out.u_tex3   = GLX(GetUniformLocation)(p, "uTex3");""", """    out.u_tex3   = GLX(GetUniformLocation)(p, "uTex3");
    out.u_mat    = GLX(GetUniformLocation)(p, "dil_Matrix");"""),
("""    Program                                effects[7];
    std::vector<std::pair<std::string, Program>> custom;""", """    Program                                effects[7];
    std::vector<std::pair<std::string, Program>> custom;
    // ShaderEffects with a vertex stage of their own, keyed by
    // both texts.
    std::vector<std::pair<std::string, Program>> custom_vs;"""),
("""    for (auto& e : b.custom)
        if (e.second.prog) GLX(DeleteProgram)(e.second.prog);
    for (Program& p : b.variants)""", """    for (auto& e : b.custom)
        if (e.second.prog) GLX(DeleteProgram)(e.second.prog);
    for (auto& e : b.custom_vs)
        if (e.second.prog) GLX(DeleteProgram)(e.second.prog);
    for (Program& p : b.variants)"""),
("""bool build_program(Program& out, const char* fragment_body, const char* what)
{
    const GLuint vs = compile(GL_VERTEX_SHADER, kVertexBody);""", """bool build_program(Program& out, const char* fragment_body, const char* what, const char* vertex_body = nullptr)
{
    const GLuint vs = compile(GL_VERTEX_SHADER, vertex_body ? vertex_body : kVertexBody);"""),
("""Program* custom_program(const char* source)
{""", """// What a ShaderEffect's vertex stage is compiled inside: the
// vertex as the main program takes it, dil_Vertex and dil_MultiTexCoord0 filled
// in before the stage's own main() -- renamed, and run from ours -- and its
// numbers on the same four vec4s as the fragment's.
const char* kCustomVertexPrelude =
    "uniform highp mat4 dil_Matrix;\\n"
    "uniform highp vec4 uU[4];\\n"
    "layout(location = 0) in vec2 aPos;\\n"
    "layout(location = 1) in vec2 aUV;\\n"
    "layout(location = 2) in vec4 aCol;\\n"
    "out highp vec2 vUV;\\n"
    "out lowp  vec4 vCol;\\n"
    "#define dil_TexCoord0 vUV\\n"
    "#define dil_Opacity (1.0)\\n"
    "#define u0 (uU[0].x)\\n"
    "#define u1 (uU[0].y)\\n"
    "#define u2 (uU[0].z)\\n"
    "#define u3 (uU[0].w)\\n"
    "#define u4 (uU[1].x)\\n"
    "#define u5 (uU[1].y)\\n"
    "#define u6 (uU[1].z)\\n"
    "#define u7 (uU[1].w)\\n"
    "highp vec4 dil_Vertex;\\n"
    "highp vec2 dil_MultiTexCoord0;\\n"
    "#define main dil_user_main\\n";
const char* kCustomVertexTail =
    "\\n#undef main\\n"
    "void main()\\n"
    "{\\n"
    "    dil_Vertex = vec4(aPos, 0.0, 1.0);\\n"
    "    dil_MultiTexCoord0 = aUV;\\n"
    "    vUV = aUV;\\n"
    "    vCol = aCol;\\n"
    "    dil_user_main();\\n"
    "}\\n";

Program* custom_program(const char* source);

// A ShaderEffect's program with its own vertex stage.
Program* custom_vs_program(const char* vertex, const char* fragment)
{
    if (!vertex || !*vertex || !fragment || !*fragment)
        return nullptr;
    Backend& b = be();
    const std::string key = std::string(vertex) + '\\x01' + fragment;
    for (auto& e : b.custom_vs)
        if (e.first == key)
            return e.second.prog ? &e.second : nullptr;
    const std::string vs = std::string(kCustomVertexPrelude) + vertex + kCustomVertexTail;
    const std::string fs = std::string(kCustomPrelude) + fragment;
    Program p;
    const bool ok = build_program(p, fs.c_str(), "ShaderEffect vertex", vs.c_str());
    b.custom_vs.push_back({ key, p });
    return ok ? &b.custom_vs.back().second : nullptr;
}

Program* custom_program(const char* source)
{"""),
("""                into(out, *pr);
                // A ShaderEffect's numbers and its own textures (the graphics work
                // C5): an Image's picture, or the layer its item was drawn
                // into, on units 1..3; white where there is none.
                const CustomEffect* ce = fx.kind == EffectKind::Custom && fx.custom >= 0 &&
                                                 (size_t)fx.custom < dl.customs().size()
                                             ? &dl.customs()[(size_t)fx.custom] : nullptr;""",
 """                // A ShaderEffect's numbers and its own textures (the graphics work
                // C5): an Image's picture, or the layer its item was drawn
                // into, on units 1..3; white where there is none.
                const CustomEffect* ce = fx.kind == EffectKind::Custom && fx.custom >= 0 &&
                                                 (size_t)fx.custom < dl.customs().size()
                                             ? &dl.customs()[(size_t)fx.custom] : nullptr;
                // ...and its vertex stage over its mesh (C6), when it has one
                // that compiles: drawn instead of the one quad.
                const Program* vpr = ce && ce->vertex >= 0
                                         ? custom_vs_program(dl.shader(ce->vertex), dl.shader(fx.program))
                                         : nullptr;
                into(out, vpr ? *vpr : *pr);"""),
("""                set_effect_uniforms(*pr, fx, tw, th, 0.0f, 0.0f, ce);
                draw_fx_quad(b, tw, th);
                result = out;""", """                set_effect_uniforms(vpr ? *vpr : *pr, fx, tw, th, 0.0f, 0.0f, ce);
                if (vpr)
                {
                    float m[16];
                    ortho(0.0f, 0.0f, (float)tw, (float)th, true, m);
                    scale_columns_dp(m, ce->dp);
                    if (vpr->u_mat >= 0)
                        GLX(UniformMatrix4fv)(vpr->u_mat, 1, GL_FALSE, m);
                    std::vector<float> mesh;
                    effect_mesh(*ce, tw, th, mesh);
                    GLX(BindVertexArray)(b.fx_vao);
                    GLX(BindBuffer)(GL_ARRAY_BUFFER, b.fx_vbo);
                    GLX(BufferData)(GL_ARRAY_BUFFER, (GLsizeiptr)(mesh.size() * sizeof(float)), mesh.data(),
                                    GL_STREAM_DRAW);
                    GLX(EnableVertexAttribArray)(0);
                    GLX(EnableVertexAttribArray)(1);
                    GLX(DisableVertexAttribArray)(2);
                    GLX(VertexAttribPointer)(0, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), (const void*)0);
                    GLX(VertexAttribPointer)(1, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float),
                                             (const void*)(sizeof(float) * 2));
                    GLX(VertexAttrib4f)(2, 1.0f, 1.0f, 1.0f, 1.0f);
                    glDrawArrays(GL_TRIANGLES, 0, (GLsizei)(mesh.size() / 4));
                }
                else
                    draw_fx_quad(b, tw, th);
                result = out;"""),
])

# ------------------------------------------------------------------ D3D11
patch('dil/render/dil_d3d11.cpp', [
("""    ComPtr<ID3D11Buffer>        cb;""", """    ComPtr<ID3D11Buffer>        cb;
    ComPtr<ID3D11Buffer>        cb_vs;     // a ShaderEffect vertex stage's dil_Matrix, made when first asked
    ComPtr<ID3D11Buffer>        mesh_vbo;  // ...and the grid it runs over
    size_t                      mesh_size = 0;"""),
("""struct CustomShader
{
    std::string                  glsl;
    std::vector<unsigned char>   code;
    ComPtr<ID3D11PixelShader>    ps;
    bool                         tried = false;
};""", """struct CustomShader
{
    std::string                  glsl;
    std::vector<unsigned char>   code;
    ComPtr<ID3D11PixelShader>    ps;
    ComPtr<ID3D11VertexShader>   vs;      // the same text as a vertex stage
    bool                         tried = false;
};"""),
("""//-----------------------------------------------------------------------------
// Layer targets
//-----------------------------------------------------------------------------
""", """// A ShaderEffect's vertex stage: dilc's vs_4_0 bytecode,
// registered under its text like a pixel shader's.
ID3D11VertexShader* custom_vs(const char* glsl)
{
    if (!glsl || !*glsl)
        return nullptr;
    Backend& b = be();
    for (CustomShader& c : b.custom)
        if (c.glsl == glsl && c.vs)
            return c.vs.Get();
    for (const CustomShader& r : registry())
        if (r.glsl == glsl)
        {
            CustomShader c;
            c.glsl  = glsl;
            c.tried = true;
            c.code  = r.code;
            const HRESULT hr = b.dev->CreateVertexShader(c.code.data(), c.code.size(), nullptr, c.vs.GetAddressOf());
            if (FAILED(hr))
            {
                complain("CreateVertexShader", hr);
                return nullptr;
            }
            b.custom.push_back(std::move(c));
            return b.custom.back().vs.Get();
        }
    ::dil::log_error("dil", "a ShaderEffect's vertex stage has no Direct3D 11 shader: dilc did not translate it "
                             "(build with dilc --hlsl-fxc)");
    return nullptr;
}

//-----------------------------------------------------------------------------
// Layer targets
//-----------------------------------------------------------------------------
"""),
("""                if (ce)
                {
                    ID3D11ShaderResourceView* ex[3] = {};""", """                // Its vertex stage over its mesh, when it has one.
                ID3D11VertexShader* cvs = ce && ce->vertex >= 0 ? custom_vs(dl.shader(ce->vertex)) : nullptr;
                if (ce)
                {
                    ID3D11ShaderResourceView* ex[3] = {};"""),
("""                draw_fx_quad(tw, th);
                if (ce)
                {
                    ID3D11ShaderResourceView* none[3] = {};
                    cx->PSSetShaderResources(1, 3, none);
                }
                result = out;""", """                if (cvs)
                {
                    // dil_Matrix: dp to clip space over the target, y down, column-major as GL's.
                    float m[16] = { 2.0f / (float)tw, 0, 0, 0, 0, -2.0f / (float)th, 0, 0,
                                    0, 0, 0, 0, -1.0f, 1.0f, 0, 1.0f };
                    scale_columns_dp(m, ce->dp);
                    static size_t have_cb = 0;
                    if (!b.cb_vs)
                        have_cb = 0;
                    if (ensure_buffer(b.cb_vs, have_cb, sizeof m, D3D11_BIND_CONSTANT_BUFFER))
                    {
                        upload(b.cb_vs.Get(), m, sizeof m);
                        ID3D11Buffer* cbs[1] = { b.cb_vs.Get() };
                        cx->VSSetConstantBuffers(1, 1, cbs);
                    }
                    std::vector<float> mesh;
                    effect_mesh(*ce, tw, th, mesh);
                    std::vector<FxVert> vtx_mesh(mesh.size() / 4);
                    for (size_t q = 0; q < vtx_mesh.size(); ++q)
                        vtx_mesh[q] = FxVert{ mesh[q * 4], mesh[q * 4 + 1], mesh[q * 4 + 2], mesh[q * 4 + 3], 0xFFFFFFFFu };
                    if (!b.mesh_vbo)
                        b.mesh_size = 0;
                    if (ensure_buffer(b.mesh_vbo, b.mesh_size, vtx_mesh.size() * sizeof(FxVert), D3D11_BIND_VERTEX_BUFFER))
                    {
                        upload(b.mesh_vbo.Get(), vtx_mesh.data(), vtx_mesh.size() * sizeof(FxVert));
                        const UINT st = sizeof(FxVert), off = 0;
                        ID3D11Buffer* vb[1] = { b.mesh_vbo.Get() };
                        cx->IASetVertexBuffers(0, 1, vb, &st, &off);
                        cx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
                        cx->VSSetShader(cvs, nullptr, 0);
                        cx->Draw((UINT)vtx_mesh.size(), 0);
                        cx->VSSetShader(b.vs.Get(), nullptr, 0);
                    }
                }
                else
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
("""VkPipeline make_pipeline(VkShaderModule frag, bool blend, BlendMode mode = BlendMode::Normal)
{
    Ctx& c = V();
    VkPipelineShaderStageCreateInfo st[2]{};
    st[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    st[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    st[0].module = c.vert;""", """VkPipeline make_pipeline(VkShaderModule frag, bool blend, BlendMode mode = BlendMode::Normal,
                         VkShaderModule vert = VK_NULL_HANDLE)
{
    Ctx& c = V();
    VkPipelineShaderStageCreateInfo st[2]{};
    st[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    st[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    st[0].module = vert ? vert : c.vert;"""),
("""    VkDescriptorBufferInfo vert{ c.ubo.b, 0, 64 };""",
 """    // The vertex block: uProj, or a ShaderEffect vertex stage's 144 bytes.
    VkDescriptorBufferInfo vert{ c.ubo.b, 0, kUboAlign };"""),
("""    Pipe                variants[(int)Variant::Count];   // the shader variants, made when first asked""",
 """    Pipe                variants[(int)Variant::Count];   // the shader variants, made when first asked
    // ShaderEffects with a vertex stage: the stage's module and the pipeline it makes with the fragment's.
    struct VsPipe
    {
        std::string    key;
        VkShaderModule vs   = VK_NULL_HANDLE;
        VkPipeline     pipe = VK_NULL_HANDLE;
    };
    std::vector<VsPipe> vs_pipes;"""),
("""        for (Pipe& p : c.variants) free_pipe(p);""", """        for (Pipe& p : c.variants) free_pipe(p);
        for (Ctx::VsPipe& p : c.vs_pipes)
        {
            if (p.pipe) VKT(vkDestroyPipeline)(c.dev, p.pipe, nullptr);
            if (p.vs)   VKT(vkDestroyShaderModule)(c.dev, p.vs, nullptr);
        }
        c.vs_pipes.clear();"""),
("""                const CustomEffect* ce = fx.kind == EffectKind::Custom && fx.custom >= 0 &&
                                                 (size_t)fx.custom < dl.customs().size()
                                             ? &dl.customs()[(size_t)fx.custom] : nullptr;
                const FragBlock fb = fx.kind == EffectKind::Custom ? custom_block(ce) : frag_block(&fx, tw, th, 0.0f, 0.0f, false);
                const bool extras = ce && (ce->tex[0] || ce->tex[1] || ce->tex[2] || ce->key[0] || ce->key[1] || ce->key[2]);""",
 """                const CustomEffect* ce = fx.kind == EffectKind::Custom && fx.custom >= 0 &&
                                                 (size_t)fx.custom < dl.customs().size()
                                             ? &dl.customs()[(size_t)fx.custom] : nullptr;
                const FragBlock fb = fx.kind == EffectKind::Custom ? custom_block(ce) : frag_block(&fx, tw, th, 0.0f, 0.0f, false);
                // A vertex stage over a mesh: its pipeline, made from its SPIR-V with the fragment's.
                VkPipeline vs_pipe = VK_NULL_HANDLE;
                if (ce && ce->vertex >= 0 && dl.shader(ce->vertex) && pr->frag)
                {
                    const std::string vkey = std::string(dl.shader(ce->vertex)) + '\\x01' + dl.shader(fx.program);
                    for (const Ctx::VsPipe& p : c.vs_pipes)
                        if (p.key == vkey)
                            vs_pipe = p.pipe;
                    if (!vs_pipe)
                    {
                        Ctx::VsPipe np;
                        np.key = vkey;
                        for (CustomShader& s : c.customs)
                            if (s.glsl == dl.shader(ce->vertex) && !s.words.empty())
                                np.vs = make_module(s.words.data(), s.words.size() * 4);
                        if (np.vs)
                            np.pipe = make_pipeline(pr->frag, false, BlendMode::Normal, np.vs);
                        vs_pipe = np.pipe;
                        c.vs_pipes.push_back(np);
                    }
                }
                const bool extras = vs_pipe || (ce && (ce->tex[0] || ce->tex[1] || ce->tex[2] || ce->key[0] || ce->key[1] || ce->key[2]));"""),
("""                    begin_pass(rec, c.targets[(size_t)out].fb, c.rp_layer, w, h, transparent);
                    use_pipe(rec, pr->blend_off);
                    const uint32_t offs[2] = { ubo_block(fb.d, sizeof fb.d), ubo_block(m, sizeof m) };
                    VKT(vkCmdBindDescriptorSets)(rec.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, c.pl, 0, 1, &set, 2, offs);
                    draw_fx_quad(rec, w, h);""", """                    begin_pass(rec, c.targets[(size_t)out].fb, c.rp_layer, w, h, transparent);
                    use_pipe(rec, vs_pipe ? vs_pipe : pr->blend_off);
                    if (vs_pipe)
                    {
                        // The vertex block: { mat4 dil_Matrix; vec4 dil_u0..3; float dil_Opacity; } (144 bytes),
                        // and the mesh, in a buffer let go after the frame's fence.
                        uint8_t vb[144] = {};
                        scale_columns_dp(m, ce->dp);
                        memcpy(vb, m, 64);
                        memcpy(vb + 64, ce->u, 64);
                        const float one = 1.0f;
                        memcpy(vb + 128, &one, 4);
                        const uint32_t offs[2] = { ubo_block(fb.d, sizeof fb.d), ubo_block(vb, sizeof vb) };
                        VKT(vkCmdBindDescriptorSets)(rec.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, c.pl, 0, 1, &set, 2, offs);
                        std::vector<float> mesh;
                        effect_mesh(*ce, w, h, mesh);
                        std::vector<DrawVert> dv(mesh.size() / 4);
                        for (size_t q = 0; q < dv.size(); ++q)
                        {
                            dv[q].pos = Vec2(mesh[q * 4], mesh[q * 4 + 1]);
                            dv[q].uv  = Vec2(mesh[q * 4 + 2], mesh[q * 4 + 3]);
                            dv[q].col = 0xFFFFFFFFu;
                        }
                        Buf mb;
                        if (make_buffer(mb, (VkDeviceSize)(dv.size() * sizeof(DrawVert)), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, true))
                        {
                            memcpy(mb.map, dv.data(), dv.size() * sizeof(DrawVert));
                            const VkDeviceSize zero_off = 0;
                            VKT(vkCmdBindVertexBuffers)(rec.cmd, 0, 1, &mb.b, &zero_off);
                            VKT(vkCmdDraw)(rec.cmd, (uint32_t)dv.size(), 1, 0, 0);
                            c.upload_bufs.push_back(mb);
                        }
                    }
                    else
                    {
                        const uint32_t offs[2] = { ubo_block(fb.d, sizeof fb.d), ubo_block(m, sizeof m) };
                        VKT(vkCmdBindDescriptorSets)(rec.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, c.pl, 0, 1, &set, 2, offs);
                        draw_fx_quad(rec, w, h);
                    }"""),
])

# ------------------------------------------------------------------ Metal
patch('dil/render/dil_metal.mm', [
("""id<MTLRenderPipelineState> make_pipeline(id<MTLFunction> frag, bool blend, BlendMode mode = BlendMode::Normal)
{
    Ctx& c = M();
    MTLRenderPipelineDescriptor* d = [[MTLRenderPipelineDescriptor alloc] init];
    d.vertexFunction   = c.vert;""", """id<MTLRenderPipelineState> make_pipeline(id<MTLFunction> frag, bool blend, BlendMode mode = BlendMode::Normal,
                                         id<MTLFunction> vert = nil)
{
    Ctx& c = M();
    MTLRenderPipelineDescriptor* d = [[MTLRenderPipelineDescriptor alloc] init];
    d.vertexFunction   = vert ? vert : c.vert;"""),
("""    id<MTLTexture>            backdrop = nil;   // the copy a blend mode reads, grown""",
 """    id<MTLTexture>            backdrop = nil;   // the copy a blend mode reads, grown
    // ShaderEffects with a vertex stage: the pipeline of the stage with the fragment, by both texts.
    std::vector<std::pair<std::string, id<MTLRenderPipelineState>>> vs_pipes;"""),
("""                // A ShaderEffect's own textures at [[texture(3..5)]], set before the
                // pass draws: into() opens a new encoder, so they are set through a hook it calls.
                extra_textures = ce;""", """                // A vertex stage over a mesh: its pipeline, from its MSL (entry
                // dil_EffectVert) with the fragment's function.
                vs_state = nil;
                if (ce && ce->vertex >= 0 && dl.shader(ce->vertex) && pr->frag)
                {
                    const std::string vkey = std::string(dl.shader(ce->vertex)) + '\\x01' + dl.shader(fx.program);
                    for (const auto& p : c.vs_pipes)
                        if (p.first == vkey)
                            vs_state = p.second;
                    if (!vs_state)
                    {
                        for (const CustomShader& s : c.customs)
                            if (s.glsl == dl.shader(ce->vertex) && !s.msl.empty())
                                if (id<MTLFunction> vf = function(s.msl.c_str(), "dil_EffectVert"))
                                    vs_state = make_pipeline(pr->frag, false, BlendMode::Normal, vf);
                        c.vs_pipes.push_back({ vkey, vs_state });
                    }
                }
                // A ShaderEffect's own textures at [[texture(3..5)]], set before the
                // pass draws: into() opens a new encoder, so they are set through a hook it calls.
                extra_textures = ce;"""),
("""                const bool drew = into(out, pr->blend_off, c.targets[(size_t)si].t.tex, fb);
                extra_textures = nullptr;""", """                const bool drew = into(out, vs_state ? vs_state : pr->blend_off, c.targets[(size_t)si].t.tex, fb);
                extra_textures = nullptr;
                vs_state       = nil;"""),
("""            const CustomEffect*     extra_textures = nullptr;   // a ShaderEffect's own, for into()""",
 """            const CustomEffect*     extra_textures = nullptr;   // a ShaderEffect's own, for into()
            id<MTLRenderPipelineState> vs_state   = nil;       // its vertex stage's pipeline (C6), for into()"""),
("""                draw_fx_quad(rec, w, h);
                return true;
            };""", """                if (vs_state && extra_textures)
                {
                    // The vertex block, { float4x4 dil_Matrix; float4 dil_u0..3; float dil_Opacity; } (144
                    // bytes) at [[buffer(1)]], and the mesh at [[buffer(0)]].
                    uint8_t vb[144] = {};
                    scale_columns_dp(m, extra_textures->dp);
                    memcpy(vb, m, 64);
                    memcpy(vb + 64, extra_textures->u, 64);
                    const float one = 1.0f;
                    memcpy(vb + 128, &one, 4);
                    [rec.enc setVertexBytes:vb length:sizeof vb atIndex:1];
                    std::vector<float> mesh;
                    effect_mesh(*extra_textures, w, h, mesh);
                    std::vector<DrawVert> dv(mesh.size() / 4);
                    for (size_t q = 0; q < dv.size(); ++q)
                    {
                        dv[q].pos = Vec2(mesh[q * 4], mesh[q * 4 + 1]);
                        dv[q].uv  = Vec2(mesh[q * 4 + 2], mesh[q * 4 + 3]);
                        dv[q].col = 0xFFFFFFFFu;
                    }
                    id<MTLBuffer> mb = [c.dev newBufferWithBytes:dv.data()
                                                          length:dv.size() * sizeof(DrawVert)
                                                         options:MTLResourceStorageModeShared];
                    [rec.enc setVertexBuffer:mb offset:0 atIndex:0];
                    [rec.enc drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:dv.size()];
                    return true;
                }
                draw_fx_quad(rec, w, h);
                return true;
            };"""),
])
print('ok')
