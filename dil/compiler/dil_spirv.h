// dilc's GLSL -> SPIR-V emitter.
//
// The Vulkan backend (dil/render/dil_vulkan.cpp) has no GLSL compiler on the
// user's machine, so dilc writes SPIR-V itself: from the same checked front end
// dil_hlsl.cpp stands on (dil_glsl_subset.h), for a ShaderEffect's body and for
// DIL's own built-in shaders. No glslang, no shaderc: the emitter writes the
// binary words directly. A construct outside the documented subset is an error
// that names it, as it is for HLSL.
//
// A ShaderEffect fragment shader's interface:
//   set 0, binding 0   combined image sampler `source`
//   set 0, binding 1   uniform block { vec4 u[2]; float dil_Opacity; }
//                        (u0..u3 = u[0].xyzw, u4..u7 = u[1].xyzw; std140)
//   location 0 in      vec2 dil_TexCoord0
//   location 0 out     vec4 fColor
// The entry point is named "main"; the module is SPIR-V 1.0.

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

// A loose `uniform` of a built-in shader, as laid out in its uniform block
// (std140): where the backend writes it.
struct SpirvUniform
{
    std::string name;
    uint32_t    offset = 0;
    uint32_t    size   = 0;
};

struct SpirvResult
{
    bool                      ok = false;
    std::vector<uint32_t>     words;      // the module, when ok
    std::string               error;      // "line 4: `mat3` is outside the ShaderEffect subset ..." when !ok
    std::vector<SpirvUniform> uniforms;   // builtin_to_spirv(): the block's members
    uint32_t                  uniform_size = 0;   // ...and the block's size in bytes
};

// Translates one `fragment { ... }` body; `iface` is its own uniforms and
// samplers, laid out (dil_glsl_subset.h), when it declares any.
SpirvResult glsl_to_spirv(const std::string& glsl, const glsl::EffectIface* iface = nullptr);

// What stage a built-in shader is.
enum class SpirvStage { Vertex, Fragment };

// Translates a complete built-in shader: the subset a ShaderEffect is, plus
// `uniform`, `in`/`out` and `layout(location=)`/`layout(set=,binding=)`
// declarations, mat4, sampler2D and, in a vertex shader, gl_Position.
//
// Interface of a built-in shader: every `uniform sampler2D` is a combined image
// sampler at set 0, binding 0 (or its layout(binding=)); every other loose
// `uniform` is a member of one std140 block, in declaration order, at set 0,
// binding 1 in a fragment shader and binding 2 in a vertex shader; `in` and
// `out` take locations in declaration order unless layout(location=) says. Like
// OpenGL's, Vulkan's clip space differs from what the GLSL was written for in
// Y and depth: the backend's projection and viewport absorb that.
// `line_offset` is how many wrapper lines the caller prepended to the user's
// own text (glsl::effect_vertex_prefix_lines()); it is subtracted from the
// line an error reports, so the error names the user's line (dilc review
// pass 2, 2026-10-18).
SpirvResult builtin_to_spirv(const std::string& glsl, SpirvStage stage, int line_offset = 0);

// The header `--spirv-builtins` writes: one `static const uint32_t k<Name>[]`
// per built-in shader. False, with `error`, when one does not translate.
bool write_builtin_header(const std::string& path, std::string& error);

} // namespace dilc
