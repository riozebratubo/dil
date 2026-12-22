// dilc's GLSL -> Metal Shading Language emitter.
//
// The Metal backend (dil/render/dil_metal.mm) compiles MSL source at start
// (newLibraryWithSource); it has no GLSL compiler, so dilc
// writes the MSL: from the same checked front end dil_hlsl.cpp and
// dil_spirv.cpp stand on (dil_glsl_subset.h), for a ShaderEffect's body and
// for DIL's own built-in shaders. A construct outside the documented subset is
// an error that names it, in the same words as for HLSL and SPIR-V. The output
// is MSL 2.1 (macOS 10.14 and later), one complete library per shader.
//
// A ShaderEffect fragment shader's interface:
//   struct DilEffectIn { float4 position [[position]];
//                        float2 dil_TexCoord0 [[user(locn0)]]; };
//   struct DilEffectU  { float4 u[4]; float dil_Opacity; };
//                        (u0..u3 = u[0].xyzw, u4..u7 = u[1].xyzw, u[2..3] a
//                         custom shader's own uniforms; 80 bytes, dil_Opacity
//                         at 64 -- the same offsets as SPIR-V's std140 block)
//   fragment float4 dil_effect(DilEffectIn in [[stage_in]],
//                              texture2d<float> source [[texture(0)]],
//                              sampler source_smp [[sampler(0)]],
//                              constant DilEffectU& U [[buffer(0)]])
// The returned colour is fColor (color 0). texture(source, uv) reads
// source.sample(source_smp, uv, level(0.0)): an explicit LOD 0, as the HLSL
// (SampleLevel) and SPIR-V (ExplicitLod) emitters read it, since an effect's
// source has no mip chain. dil_TexCoord0 is used as written: GL's texture origin
// is the bottom-left and Metal's the top-left, so the backend's vertex shader
// supplies coordinates that keep the layer upright (as the Vulkan backend
// does), and the shader is not flipped here.
//
// A built-in shader's interface (builtin_to_msl): the entry point is
// dil_<Name>, every other name the shader defines lives in namespace
// dil_<Name>_ns, so the built-ins can also be concatenated into one library.
//   vertex:   `in` attributes are a [[stage_in]] struct, each at
//             [[attribute(location)]] (the backend's vertex descriptor, buffer
//             index 0); the loose uniforms are one struct at [[buffer(1)]];
//             the outputs are a struct with gl_Position at [[position]] and
//             location N at [[user(locnN)]].
//   fragment: the `in`s are a [[stage_in]] struct at [[user(locnN)]]; the loose
//             uniforms are one struct at [[buffer(0)]]; each
//             `uniform sampler2D` is [[texture(b)]] + [[sampler(b)]], b its
//             binding (declaration order from 0, or layout(binding=)); the one
//             output is the returned float4 (color 0).
// The uniform struct is laid out exactly as std140 lays out SPIR-V's block: a
// vec3 is a packed_float3 at a 16-byte-aligned offset, padding is explicit,
// and the size is rounded up to 16. The offsets reported in `uniforms` are the
// Metal struct's (and equal to SPIR-V's). Metal's clip space, like Vulkan's,
// differs from GL's in depth (and the framebuffer origin): the backend's
// projection and viewport absorb that, the shaders are not changed.

#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace dilc {
namespace glsl {
struct EffectIface;
}
}

namespace dilc {

// A loose `uniform` of a built-in shader: where in its uniform struct the
// backend writes it.
struct MslUniform
{
    std::string name;
    uint32_t    offset = 0;
    uint32_t    size   = 0;
};

struct MslResult
{
    bool                    ok = false;
    std::string             source;     // the complete MSL library, when ok
    std::string             error;      // "line 4: `mat3` is outside the ShaderEffect subset ..." when !ok
    std::vector<MslUniform> uniforms;   // builtin_to_msl(): the uniform struct's members
    uint32_t                uniform_size = 0;   // ...and its size in bytes (80 for an effect)
};

// Translates one `fragment { ... }` body; the entry point is `dil_effect`.
// `iface` is its own uniforms and samplers, when it declares any.
MslResult glsl_to_msl(const std::string& glsl, const glsl::EffectIface* iface = nullptr);

// What stage a built-in shader is.
enum class MslStage { Vertex, Fragment };

// Translates a complete built-in shader (the subset of builtin_to_spirv: plus
// `uniform`, `in`/`out`, layout(location=/binding=), mat4, sampler2D and
// gl_Position) into a library whose entry point is dil_<name>. `line_offset`
// is how many wrapper lines the caller prepended to the user's own text
// (glsl::effect_vertex_prefix_lines()); it is subtracted from the line an
// error reports, so the error names the user's line (dilc review pass 2,
// 2026-10-18).
MslResult builtin_to_msl(const std::string& glsl, MslStage stage, const std::string& name,
                         int line_offset = 0);

// A ShaderEffect body with the effect interface, but named as a built-in is
// (entry dil_<name>, namespace dil_<name>_ns): the built-ins' passthrough.
MslResult effect_builtin_to_msl(const std::string& glsl, const std::string& name);

// The header `--msl-builtins` writes (dil_builtin_shaders.cpp): one
// `inline constexpr char kMsl<Name>[]` per built-in shader, entry dil_<Name>,
// plus the uniform offsets. False, with `error`, when one does not translate.
bool write_msl_builtin_header(const std::string& path, std::string& error);

} // namespace dilc
