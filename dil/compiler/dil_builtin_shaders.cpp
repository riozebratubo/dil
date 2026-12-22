// DIL's built-in shaders, in GLSL, for `dilc --spirv-builtins <out.h>` and
// `dilc --msl-builtins <out.h>`.
//
// dil/render/dil_gl.cpp compiles the same programs from its own GLSL strings
// (GLES 3 / GL 3.3 compile them at run time). The Vulkan and Metal backends
// have no GLSL compiler, so dilc emits these as SPIR-V and as MSL when DIL is
// built. They are the GL
// shaders, line for line, in the subset dil_glsl_subset.h accepts:
//   * every fragment shader declares the same loose uniforms, so one std140
//     block (set 0, binding 1) serves them all and the backend writes it once;
//   * `uPremulSrc` joins the effect uniforms, because the main fragment shader
//     and the effects share the block.
//
// Update both places together when a built-in shader changes.

#include "dil_msl.h"
#include "dil_spirv.h"

// The shader variants' bodies, shared with dil_gl.cpp's run-time
// compile so there is one copy.
#include "../render/dil_variant_glsl.h"

#include <cstdio>
#include <fstream>

namespace dilc {

namespace {

struct Builtin
{
    const char* name;      // k<Name> in the header
    SpirvStage  stage;
    const char* source;
};

const char* const kVertex =
    "uniform mat4 uProj;\n"
    "layout(location = 0) in vec2 aPos;\n"
    "layout(location = 1) in vec2 aUV;\n"
    "layout(location = 2) in vec4 aCol;\n"
    "out highp vec2 vUV;\n"
    "out lowp  vec4 vCol;\n"
    "void main()\n"
    "{\n"
    "    vUV = aUV;\n"
    "    vCol = aCol;\n"
    "    gl_Position = uProj * vec4(aPos, 0.0, 1.0);\n"
    "}\n";

// What every fragment built-in declares (dil_gl.cpp's kEffectUniforms, plus
// uPremulSrc from the main fragment shader).
const char* const kFragmentInterface =
    "uniform sampler2D uTex;\n"
    "uniform highp vec2  uStep;\n"
    "uniform highp float uRadius;\n"
    "uniform highp float uAmount;\n"
    "uniform lowp  vec4  uColor;\n"
    "uniform highp vec2  uOffset;\n"
    "uniform lowp float  uPremulSrc;\n"
    // A shader variant's 64 bytes: four vec4s, as the subset has no
    // arrays. The block grows by them for every built-in; only a variant
    // reads them.
    "uniform highp vec4  uP0;\n"
    "uniform highp vec4  uP1;\n"
    "uniform highp vec4  uP2;\n"
    "uniform highp vec4  uP3;\n"
    "in highp vec2 vUV;\n"
    "in lowp  vec4 vCol;\n"
    "out lowp vec4 fColor;\n"
    "lowp vec3 straight(lowp vec4 p) { return p.a > 0.0001 ? p.rgb / p.a : vec3(0.0); }\n";

const char* const kMainFragment =
    "void main()\n"
    "{\n"
    "    fColor = vCol * texture(uTex, vUV);\n"
    "}\n";

const char* const kBlur =
    "const int kMax = 24;\n"
    "void main()\n"
    "{\n"
    "    highp float r   = max(uRadius, 0.0);\n"
    "    highp float s   = max(r * 0.5, 0.5);\n"
    "    highp float inv = 1.0 / (2.0 * s * s);\n"
    "    highp vec4  sum  = texture(uTex, vUV);\n"
    "    highp float wsum = 1.0;\n"
    "    for (int i = 1; i <= kMax; ++i)\n"
    "    {\n"
    "        highp float d = float(i);\n"
    "        if (d > r * 1.5) break;\n"
    "        highp float w = exp(-d * d * inv);\n"
    "        sum  += (texture(uTex, vUV + uStep * d) + texture(uTex, vUV - uStep * d)) * w;\n"
    "        wsum += 2.0 * w;\n"
    "    }\n"
    "    fColor = vCol * (sum / wsum);\n"
    "}\n";

const char* const kShadow =
    "void main()\n"
    "{\n"
    "    highp float a = texture(uTex, vUV - uOffset).a * uColor.a;\n"
    "    fColor = vCol * vec4(uColor.rgb * a, a);\n"
    "}\n";

// A ShaderEffect that draws its layer as it is: what the Vulkan backend runs
// when an effect's own SPIR-V is missing. Written as an effect body.
const char* const kEffectPassthrough =
    "void main() { fColor = texture(source, dil_TexCoord0); }\n";

struct Source
{
    const char* name;
    SpirvStage  stage;
    std::string text;
    bool        effect;   // a ShaderEffect body, not a full built-in
};

std::vector<Source> sources()
{
    const std::string fi = kFragmentInterface;
    return {
        { "MainVert", SpirvStage::Vertex, kVertex, false },
        { "MainFrag", SpirvStage::Fragment, fi + kMainFragment, false },
        { "BlurFrag", SpirvStage::Fragment, fi + kBlur, false },
        { "ShadowFrag", SpirvStage::Fragment, fi + kShadow, false },
        { "EffectPassthroughFrag", SpirvStage::Fragment, kEffectPassthrough, true },
        // The shader variants, in the same interface: a backend
        // registers one only where the feature that draws with it is linked.
        { "GradientFrag", SpirvStage::Fragment, fi + dil::variant_glsl::kGradient, false },
        { "RoundClipFrag", SpirvStage::Fragment, fi + dil::variant_glsl::kRoundClip, false },
        // Its second texture, the backdrop copy, at binding 3: 1 and 2 are the
        // uniform blocks. Metal reads it as [[texture(3)]].
        { "BlendShaderFrag", SpirvStage::Fragment,
          fi + "layout(binding = 3) uniform sampler2D uTex1;\n" + dil::variant_glsl::kBlendShader, false },
        // A Canvas pattern.
        { "PatternFrag", SpirvStage::Fragment, fi + dil::variant_glsl::kPattern, false },
        // A box shadow worked out per pixel (dil_box_shadow.cpp).
        { "BoxShadowFrag", SpirvStage::Fragment, fi + dil::variant_glsl::kBoxShadow, false },
        // Distance-field glyphs (dil_text_sdf.cpp).
        { "SdfTextFrag", SpirvStage::Fragment, fi + dil::variant_glsl::kSdfText, false },
        // The graphics work's effects.
        { "ColorMatrixFrag", SpirvStage::Fragment, fi + dil::variant_glsl::kColorMatrix, false },
        { "OpacityMaskFrag", SpirvStage::Fragment,
          fi + "layout(binding = 3) uniform sampler2D uTex1;\n" + dil::variant_glsl::kOpacityMask, false },
        { "InnerShadowFrag", SpirvStage::Fragment,
          fi + "layout(binding = 3) uniform sampler2D uTex1;\n" + dil::variant_glsl::kInnerShadow, false },
    };
}

} // namespace

bool write_builtin_header(const std::string& path, std::string& error)
{
    std::string out;
    out += "// Generated by `dilc --spirv-builtins`: DIL's built-in shaders as SPIR-V 1.0\n"
           "// (dil/compiler/dil_builtin_shaders.cpp holds the GLSL). Do not edit.\n"
           "//\n"
           "// Interface (see dil_spirv.h): the vertex shader reads locations 0..2\n"
           "// (aPos, aUV, aCol), writes vUV (0) and vCol (1), and takes `uProj` from a\n"
           "// uniform block at set 0, binding 2. Every fragment shader samples a combined\n"
           "// image sampler at set 0, binding 0 and takes its numbers from one std140 block\n"
           "// at set 0, binding 1 (the offsets below); the ShaderEffect passthrough has the\n"
           "// effect interface instead (a ShaderEffect's own SPIR-V does too): binding 1 is\n"
           "// { vec4 u[4]; float dil_Opacity; } at offsets 0 and 64.\n"
           "#pragma once\n\n#include <cstdint>\n\nnamespace dil {\nnamespace gpu {\nnamespace spirv {\n\n";
    SpirvResult frag_layout;
    for (const Source& s : sources())
    {
        const SpirvResult r = s.effect ? glsl_to_spirv(s.text) : builtin_to_spirv(s.text, s.stage);
        if (!r.ok)
        {
            error = std::string("the built-in shader ") + s.name + ": " + r.error;
            return false;
        }
        if (std::string(s.name) == "MainFrag")
            frag_layout = r;
        else if (!s.effect && s.stage == SpirvStage::Fragment && r.uniforms.size() != frag_layout.uniforms.size())
        {
            error = std::string("the built-in shader ") + s.name + " does not share the fragment uniform block";
            return false;
        }
        char buf[32];
        out += std::string("inline constexpr uint32_t k") + s.name + "[] = {";
        for (size_t i = 0; i < r.words.size(); ++i)
        {
            snprintf(buf, sizeof(buf), "%s0x%08x,", i % 8 == 0 ? "\n    " : " ", r.words[i]);
            out += buf;
        }
        out += "\n};\n\n";
    }
    out += "// The fragment built-ins' uniform block (std140, set 0, binding 1).\n";
    out += "inline constexpr uint32_t kFragUniformSize = " + std::to_string(frag_layout.uniform_size) + ";\n";
    for (const SpirvUniform& u : frag_layout.uniforms)
        out += "inline constexpr uint32_t kFragUniform_" + u.name + " = " + std::to_string(u.offset) + ";   // " +
               std::to_string(u.size) + " bytes\n";
    out += "\n} // namespace spirv\n} // namespace gpu\n} // namespace dil\n";

    std::ofstream f(path, std::ios::binary);
    if (!f)
    {
        error = "cannot write " + path;
        return false;
    }
    f << out;
    return true;
}

namespace {

// `text` as a C++ string literal, one source line per piece (no raw strings:
// MSVC limits the length of one literal, not of adjacent ones).
std::string c_string(const std::string& text, const char* indent)
{
    std::string out;
    std::string line;
    for (size_t i = 0; i < text.size(); ++i)
    {
        const char c = text[i];
        if (c == '\\' || c == '"')
            line += '\\';
        if (c == '\n')
        {
            out += std::string(indent) + "\"" + line + "\\n\"\n";
            line.clear();
            continue;
        }
        line += c;
    }
    if (!line.empty())
        out += std::string(indent) + "\"" + line + "\"\n";
    return out;
}

} // namespace

bool write_msl_builtin_header(const std::string& path, std::string& error)
{
    std::string out;
    out += "// Generated by `dilc --msl-builtins`: DIL's built-in shaders as Metal Shading\n"
           "// Language 2.1 source (dil/compiler/dil_builtin_shaders.cpp holds the GLSL). Do\n"
           "// not edit.\n"
           "//\n"
           "// Each kMsl<Name> is a complete library whose entry point is dil_<Name>; the\n"
           "// rest of it lives in namespace dil_<Name>_ns, so they may also be concatenated\n"
           "// into one library. Interface (see dil_msl.h): the vertex shader reads\n"
           "// [[attribute(0..2)]] (aPos, aUV, aCol; vertex buffer 0), writes vUV\n"
           "// [[user(locn0)]] and vCol [[user(locn1)]], and takes `uProj` from a struct at\n"
           "// [[buffer(1)]] (kVertUniform*). Every fragment shader samples [[texture(0)]] with\n"
           "// [[sampler(0)]] and takes its numbers from one struct at [[buffer(0)]], laid out\n"
           "// as SPIR-V's std140 block (the kFragUniform* offsets below). The ShaderEffect\n"
           "// passthrough has the effect interface instead (a ShaderEffect's own MSL does\n"
           "// too): DilEffectIn [[stage_in]], source [[texture(0)]] + [[sampler(0)]], and\n"
           "// DilEffectU { float4 u[4]; float dil_Opacity; } at [[buffer(0)]], offsets 0, 64.\n"
           "#pragma once\n\n#include <cstdint>\n\nnamespace dil {\nnamespace gpu {\nnamespace msl {\n\n";
    MslResult frag_layout, vert_layout;
    for (const Source& s : sources())
    {
        const MslStage  stage = s.stage == SpirvStage::Vertex ? MslStage::Vertex : MslStage::Fragment;
        const MslResult r     = s.effect ? effect_builtin_to_msl(s.text, s.name) : builtin_to_msl(s.text, stage, s.name);
        if (!r.ok)
        {
            error = std::string("the built-in shader ") + s.name + ": " + r.error;
            return false;
        }
        if (std::string(s.name) == "MainFrag")
            frag_layout = r;
        else if (std::string(s.name) == "MainVert")
            vert_layout = r;
        else if (!s.effect && stage == MslStage::Fragment && r.uniforms.size() != frag_layout.uniforms.size())
        {
            error = std::string("the built-in shader ") + s.name + " does not share the fragment uniform struct";
            return false;
        }
        out += std::string("// entry point: dil_") + s.name + "\n";
        out += std::string("inline constexpr char kMsl") + s.name + "[] =\n" + c_string(r.source, "    ") + "    ;\n\n";
    }
    out += "// The fragment built-ins' uniform struct ([[buffer(0)]]; std140's offsets).\n";
    out += "inline constexpr uint32_t kFragUniformSize = " + std::to_string(frag_layout.uniform_size) + ";\n";
    for (const MslUniform& u : frag_layout.uniforms)
        out += "inline constexpr uint32_t kFragUniform_" + u.name + " = " + std::to_string(u.offset) + ";   // " +
               std::to_string(u.size) + " bytes\n";
    out += "\n// The vertex shader's uniform struct ([[buffer(1)]]).\n";
    out += "inline constexpr uint32_t kVertUniformSize = " + std::to_string(vert_layout.uniform_size) + ";\n";
    for (const MslUniform& u : vert_layout.uniforms)
        out += "inline constexpr uint32_t kVertUniform_" + u.name + " = " + std::to_string(u.offset) + ";   // " +
               std::to_string(u.size) + " bytes\n";
    out += "\n} // namespace msl\n} // namespace gpu\n} // namespace dil\n";

    std::ofstream f(path, std::ios::binary);
    if (!f)
    {
        error = "cannot write " + path;
        return false;
    }
    f << out;
    return true;
}

} // namespace dilc
