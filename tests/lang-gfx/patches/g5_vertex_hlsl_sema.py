"""The vertex stage through the HLSL translator, fxc and dilc's
sema/emit; SPIR-V and MSL through the built-in translators."""
import pathlib
import sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
from patchlib import patch  # noqa: E402

patch('dil/compiler/dil_hlsl.h', [
("""HlslResult glsl_to_hlsl(const std::string& glsl, const glsl::EffectIface* iface = nullptr);""",
 """HlslResult glsl_to_hlsl(const std::string& glsl, const glsl::EffectIface* iface = nullptr, bool vertex = false);

// A ShaderEffect's vertex stage as a complete HLSL program: the
// same prelude, dil_Matrix from a second constant buffer (b1), and the entry
// point `vs_custom`, which takes the vertex as the built-in one does and hands
// the pixel shader what it hands it.
std::string hlsl_vertex_program(const std::string& translated_body);"""),
("""bool compile_hlsl(const std::string& fxc_path, const std::string& hlsl, std::string& bytecode,
                  std::string& error);""", """bool compile_hlsl(const std::string& fxc_path, const std::string& hlsl, std::string& bytecode,
                  std::string& error, const char* profile = "ps_4_0", const char* entry = "ps_custom");"""),
])

patch('dil/compiler/dil_hlsl.cpp', [
("""HlslResult glsl_to_hlsl(const std::string& source, const glsl::EffectIface* iface)
{""", """HlslResult glsl_to_hlsl(const std::string& source, const glsl::EffectIface* iface, bool vertex)
{"""),
("""        glsl::Options o;
        o.iface = iface;
        const glsl::ParseResult checked = glsl::parse(source, o);""", """        glsl::Options o;
        o.iface = iface;
        const glsl::ParseResult checked = glsl::parse(source, o, vertex);"""),
("""    for (size_t i = 0; i < n; ++i)
    {
        const Tk& t = tk[i];

        if (t.kind == T::Space || t.kind == T::Comment)
        {
            out += t.text;
            continue;
        }""", """    // `dil_Matrix * x` is mul(dil_Matrix, x): the closing
    // parenthesis goes after the token that ends x, whichever branch emits it.
    std::vector<int> closes_after(n + 1, 0);
    auto flush_closes = [&](size_t upto) {
        static size_t done = 0;
        (void)done;
        for (size_t k = 0; k < upto && k < n; ++k)
            while (closes_after[k] > 0)
            {
                out += ")";
                --closes_after[k];
            }
    };
    // The last token of the operand that starts at `j`: a parenthesised group,
    // a call or constructor, or a name, with any .swizzle and [index] after.
    auto operand_end = [&](size_t j) -> size_t {
        auto match = [&](size_t open, const char* o, const char* c) {
            int d = 0;
            for (size_t q = open; q < n; ++q)
            {
                if (tk[q].kind != T::Punct)
                    continue;
                if (tk[q].text == o)
                    ++d;
                else if (tk[q].text == c && --d == 0)
                    return q;
            }
            return n - 1;
        };
        size_t e = j;
        if (tk[j].text == "(")
            e = match(j, "(", ")");
        else
        {
            const size_t nx = next_real(j + 1);
            if (nx < n && tk[nx].text == "(")
                e = match(nx, "(", ")");
        }
        for (;;)
        {
            const size_t nx = next_real(e + 1);
            if (nx < n && tk[nx].text == ".")
            {
                const size_t id = next_real(nx + 1);
                if (id < n && tk[id].kind == T::Ident)
                {
                    e = id;
                    continue;
                }
            }
            if (nx < n && tk[nx].text == "[")
            {
                e = match(nx, "[", "]");
                continue;
            }
            break;
        }
        return e;
    };

    for (size_t i = 0; i < n; ++i)
    {
        flush_closes(i);
        const Tk& t = tk[i];

        if (t.kind == T::Space || t.kind == T::Comment)
        {
            out += t.text;
            continue;
        }"""),
("""        if (dropped().count(w))
            continue;   // precision qualifiers mean nothing in HLSL""", """        if (dropped().count(w))
            continue;   // precision qualifiers mean nothing in HLSL

        if (w == "dil_Matrix")
        {
            const size_t star = next_real(i + 1);
            const size_t opnd = star < n ? next_real(star + 1) : n;
            if (star < n && tk[star].text == "*" && opnd < n)
            {
                out += "mul(dil_Matrix, ";
                ++closes_after[operand_end(opnd)];
                i = star;   // the operand itself is emitted by the iterations that follow
                continue;
            }
        }"""),
("""    res.ok   = true;""", """    flush_closes(n);
    res.ok   = true;"""),
("""        "Texture2D    uTex1 : register(t1);\\n\"""", """        // dil_Opacity: the effect pass draws at full strength (dil_d3d11.cpp).
        "#define dil_Opacity (1.0)\\n"
        "Texture2D    uTex1 : register(t1);\\n\""""),
("""bool compile_hlsl(const std::string& fxc_path, const std::string& hlsl, std::string& bytecode, std::string& error)
{""", """std::string hlsl_vertex_program(const std::string& body)
{
    static const char* const kPrelude =
        "cbuffer Frame : register(b0)\\n"
        "{\\n"
        "    float4 uProj;\\n"
        "    float4 uFlags;\\n"
        "    float4 uEffect;\\n"
        "    float4 uColor;\\n"
        "    float4 uOffset;\\n"
        "    float4 uU[4];\\n"
        "};\\n"
        // GL's column-major dil_Matrix, which mul(dil_Matrix, v) reads as M * v.
        "cbuffer EffectVS : register(b1)\\n"
        "{\\n"
        "    float4x4 dil_Matrix;\\n"
        "};\\n"
        "#define dil_Opacity (1.0)\\n"
        "struct VSIn  { float2 pos : POSITION; float2 uv : TEXCOORD0; float4 col : COLOR0; };\\n"
        "struct VSOut { float4 pos : SV_Position; float2 uv : TEXCOORD0; float4 col : COLOR0; };\\n"
        "static float4 dil_Vertex;\\n"
        "static float2 dil_MultiTexCoord0;\\n"
        "static float2 dil_TexCoord0;\\n"
        "static float4 gl_Position;\\n"
        "#define u0 (uU[0].x)\\n#define u1 (uU[0].y)\\n#define u2 (uU[0].z)\\n#define u3 (uU[0].w)\\n"
        "#define u4 (uU[1].x)\\n#define u5 (uU[1].y)\\n#define u6 (uU[1].z)\\n#define u7 (uU[1].w)\\n"
        "float  dil_mod(float x, float y)   { return x - y * floor(x / y); }\\n"
        "float2 dil_mod(float2 x, float y)  { return x - y * floor(x / y); }\\n"
        "float3 dil_mod(float3 x, float y)  { return x - y * floor(x / y); }\\n"
        "float4 dil_mod(float4 x, float y)  { return x - y * floor(x / y); }\\n"
        "float2 dil_mod(float2 x, float2 y) { return x - y * floor(x / y); }\\n"
        "float3 dil_mod(float3 x, float3 y) { return x - y * floor(x / y); }\\n"
        "float4 dil_mod(float4 x, float4 y) { return x - y * floor(x / y); }\\n"
        "// ---- the shader ----\\n";
    return std::string(kPrelude) + body +
           "\\n// ---- entry ----\\n"
           "VSOut vs_custom(VSIn i)\\n"
           "{\\n"
           "    dil_Vertex         = float4(i.pos, 0.0, 1.0);\\n"
           "    dil_MultiTexCoord0 = i.uv;\\n"
           "    dil_TexCoord0      = i.uv;\\n"
           "    gl_Position       = float4(0.0, 0.0, 0.0, 1.0);\\n"
           "    dil_shader_main();\\n"
           "    VSOut o;\\n"
           "    o.pos = gl_Position;\\n"
           "    o.uv  = dil_TexCoord0;\\n"
           "    o.col = i.col;\\n"
           "    return o;\\n"
           "}\\n";
}

bool compile_hlsl(const std::string& fxc_path, const std::string& hlsl, std::string& bytecode, std::string& error,
                  const char* profile, const char* entry)
{"""),
("""    std::string cmd = "\\"\\"" + fxc_path + "\\" /nologo /T ps_4_0 /E ps_custom /O3 /Fo \\"\"""",
 """    std::string cmd = "\\"\\"" + fxc_path + "\\" /nologo /T " + profile + " /E " + entry + " /O3 /Fo \\"\""""),
])

# ---- sema: the vertex stage's interface and its translations
patch('dil/compiler/dil_sema.cpp', [
("""struct EffectKindInfo
{
    dilc::glsl::EffectIface iface;
    std::string             stripped;   // the fragment without its declarations, for the translators""",
 """struct EffectKindInfo
{
    dilc::glsl::EffectIface iface;
    std::string             stripped;   // the fragment without its declarations, for the translators
    std::string             vstripped;  // the vertex stage's, empty without one"""),
("""        if (frag)
        {
            std::string err;
            if (!dilc::glsl::effect_interface(frag->value->text, k.iface, k.stripped, err))
                k.error = err;
            else
                frag->value->text = dilc::glsl::effect_gl_text(k.iface, k.stripped);
        }""", """        if (frag)
        {
            std::string err;
            if (!dilc::glsl::effect_interface(frag->value->text, k.iface, k.stripped, err))
                k.error = err;
            else
                frag->value->text = dilc::glsl::effect_gl_text(k.iface, k.stripped);
        }
        // Its vertex stage: laid out with the fragment's, and
        // what the GL backend compiles put in place of what was written.
        for (Assignment& a : e.props)
            if (a.name == "vertexShader" && a.value && a.value->kind == ExprKind::StringLit && k.error.empty())
            {
                std::string err;
                if (!dilc::glsl::effect_interface_vertex(a.value->text, k.iface, k.vstripped, err))
                    k.error = err;
                else
                    a.value->text = dilc::glsl::effect_gl_text(k.iface, k.vstripped);
            }"""),
("""                    else if (opt_.hlsl)
                        for (Assignment& sa : ch->props)
                            if (sa.name == "fragmentShader")
                                translate_shader_effect(sa, ch->kind);""",
 """                    else if (opt_.hlsl)
                        for (Assignment& sa : ch->props)
                        {
                            if (sa.name == "fragmentShader")
                                translate_shader_effect(sa, ch->kind);
                            if (sa.name == "vertexShader")
                                translate_shader_vertex(sa, ch->kind);
                        }"""),
("""    int dump_serial_  = 0;
    int spirv_serial_ = 0;
    int msl_serial_   = 0;""", """    // A ShaderEffect's vertex stage for the other backends:
    // HLSL through the effect translator and fxc (vs_4_0); SPIR-V and MSL
    // through the built-in translators, from the text rewritten as a built-in
    // vertex shader.
    void translate_shader_vertex(Assignment& a, const std::string& kind)
    {
        const EffectKindInfo* ki = effect_kind_info(kind);
        if (!ki || !a.value)
            return;
        const dilc::HlslResult r = dilc::glsl_to_hlsl(ki->vstripped, &ki->iface, true);
        if (!r.ok)
        {
            d_.error(a.loc, "ShaderEffect vertex: " + r.error);
            return;
        }
        const std::string built = dilc::glsl::effect_vertex_builtin_text(ki->iface, ki->vstripped);
        if (opt_.spirv_embed || !opt_.spirv_dir.empty())
        {
            const dilc::SpirvResult sr = dilc::builtin_to_spirv(built, dilc::SpirvStage::Vertex);
            if (!sr.ok)
            {
                d_.error(a.loc, "ShaderEffect vertex: " + sr.error);
                return;
            }
            if (opt_.spirv_embed)
                a.spirv_words = sr.words;
        }
        if (opt_.msl_embed || !opt_.msl_dir.empty())
        {
            const dilc::MslResult mr = dilc::builtin_to_msl(built, dilc::MslStage::Vertex, "EffectVert");
            if (!mr.ok)
            {
                d_.error(a.loc, "ShaderEffect vertex: " + mr.error);
                return;
            }
            if (opt_.msl_embed)
                a.msl_source = mr.source;
        }
        if (opt_.hlsl_fxc.empty())
            return;
        std::string bytes, err;
        if (!dilc::compile_hlsl(opt_.hlsl_fxc, dilc::hlsl_vertex_program(r.body), bytes, err, "vs_4_0", "vs_custom"))
        {
            d_.error(a.loc, "ShaderEffect vertex: fxc refused the HLSL dilc made from this shader:\\n" + err);
            return;
        }
        a.hlsl_bytecode = bytes;
    }

    int dump_serial_  = 0;
    int spirv_serial_ = 0;
    int msl_serial_   = 0;"""),
])

# ---- emit: register under the field the text is in
patch('dil/compiler/dil_emit.cpp', [
("""            o << "};\\n        dil::register_effect_spirv(" << e.var
              << ".fragment.c_str(), kSpirv, (unsigned)sizeof kSpirv);\\n    }\\n#endif\\n";""",
 """            o << "};\\n        dil::register_effect_spirv(" << e.var << "." << a.spec->field
              << ".c_str(), kSpirv, (unsigned)sizeof kSpirv);\\n    }\\n#endif\\n";"""),
("""              << ";\\n        dil::register_effect_msl(" << e.var << ".fragment.c_str(), kMsl);\\n    }\\n#endif\\n";""",
 """              << ";\\n        dil::register_effect_msl(" << e.var << "." << a.spec->field << ".c_str(), kMsl);\\n    }\\n#endif\\n";"""),
("""            o << "};\\n        dil::register_effect_bytecode(" << e.var
              << ".fragment.c_str(), kHlsl, (unsigned)sizeof kHlsl);\\n    }\\n#endif\\n";""",
 """            o << "};\\n        dil::register_effect_bytecode(" << e.var << "." << a.spec->field
              << ".c_str(), kHlsl, (unsigned)sizeof kHlsl);\\n    }\\n#endif\\n";"""),
])
print('ok')
