// dilc review pass 2 (2026-10-18), fixes 7 and 8: a standalone probe for
//   * the Flat decoration on an integer Fragment input (dil_spirv.cpp): no
//     shipped builtin has one, so the emitted module is written out here for
//     spirv-val, which required Flat all along;
//   * the line_offset parameter of builtin_to_spirv()/builtin_to_msl() and
//     glsl::effect_vertex_prefix_lines(): an error in a ShaderEffect vertex
//     stage wrapped by effect_vertex_builtin_text() must name the USER's
//     line, not the wrapper's.
//
// Build (from the repo root, in a VS x64 prompt):
//   cl /nologo /std:c++17 /EHsc /W4 /permissive- /utf-8 /Od ^
//      /D_CRT_SECURE_NO_WARNINGS /Idil\compiler ^
//      tests\regress\compiler-1018-p2\spirv_flat_lineoff_probe.cpp ^
//      dil\compiler\dil_glsl_subset.cpp dil\compiler\dil_spirv.cpp ^
//      dil\compiler\dil_msl.cpp ^
//      /Febuild\p2fix-shader\flat_probe.exe /Fobuild\p2fix-shader\
//
// Usage: flat_probe <out.spv>   (then: spirv-val --target-env vulkan1.0 out.spv)

#include "dil_glsl_subset.h"
#include "dil_msl.h"
#include "dil_spirv.h"

#include <cstdio>
#include <cstring>
#include <fstream>

using namespace dilc;

int main(int argc, char** argv)
{
    if (argc < 2)
    {
        fprintf(stderr, "usage: flat_probe <out.spv>\n");
        return 2;
    }
    int failures = 0;

    // 1. An integer Fragment input: the module must carry Decoration Flat (14)
    //    on it, or spirv-val refuses the entry point's interface.
    const char* frag =
        "layout(location = 0) in int code;\n"
        "layout(location = 1) in vec2 uv;\n"
        "out lowp vec4 outc;\n"
        "void main() { outc = vec4(float(code), uv.x, uv.y, 1.0); }\n";
    const SpirvResult r = builtin_to_spirv(frag, SpirvStage::Fragment);
    if (!r.ok)
    {
        printf("FLAT: builtin_to_spirv refused the probe shader: %s\n", r.error.c_str());
        ++failures;
    }
    else
    {
        std::ofstream f(argv[1], std::ios::binary);
        f.write((const char*)r.words.data(), (std::streamsize)(r.words.size() * 4));
        printf("FLAT: %zu words written to %s (run spirv-val on it)\n", r.words.size(), argv[1]);
    }

    // 2. Wrapper line numbers. The body's line 3 calls an unknown function;
    //    without the offset the error named the wrapper's line (3 + prefix).
    const glsl::EffectIface iface;   // no uniforms of its own
    const std::string body =
        "void main() {\n"
        "    gl_Position = dil_Matrix * dil_Vertex;\n"
        "    frobnicate();\n"
        "}\n";
    const std::string wrapped = glsl::effect_vertex_builtin_text(iface, body);
    const int         off     = glsl::effect_vertex_prefix_lines(iface);
    printf("LINEOFF: prefix lines = %d\n", off);

    const SpirvResult plain = builtin_to_spirv(wrapped, SpirvStage::Vertex);
    const SpirvResult moved = builtin_to_spirv(wrapped, SpirvStage::Vertex, off);
    printf("LINEOFF spirv without offset: %s\n", plain.error.c_str());
    printf("LINEOFF spirv with    offset: %s\n", moved.error.c_str());
    if (plain.ok || moved.ok || moved.error.compare(0, 7, "line 3:") != 0 ||
        plain.error.compare(0, 5 + 2, std::string("line ") + std::to_string(3 + off)) != 0)
    {
        printf("LINEOFF: FAIL (spirv)\n");
        ++failures;
    }

    const MslResult mplain = builtin_to_msl(wrapped, MslStage::Vertex, "EffectVert");
    const MslResult mmoved = builtin_to_msl(wrapped, MslStage::Vertex, "EffectVert", off);
    printf("LINEOFF msl   without offset: %s\n", mplain.error.c_str());
    printf("LINEOFF msl   with    offset: %s\n", mmoved.error.c_str());
    if (mplain.ok || mmoved.ok || mmoved.error.compare(0, 7, "line 3:") != 0)
    {
        printf("LINEOFF: FAIL (msl)\n");
        ++failures;
    }

    printf(failures ? "PROBE: %d failure(s)\n" : "PROBE: all checks passed\n", failures);
    return failures ? 1 : 0;
}
