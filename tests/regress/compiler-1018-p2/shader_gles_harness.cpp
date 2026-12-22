// dilc review pass 2 (2026-10-18), fix 1: a standalone driver for
// glsl::glsl_to_gles(), the writer that re-emits a checked ShaderEffect as
// GLSL valid under both `#version 300 es` and `#version 330 core`. It runs
// the writer without dilc's sema (which another change wires up), so the
// writer can be exercised and its output validated on every corpus case.
//
// Build (from the repo root, in a VS x64 prompt):
//   cl /nologo /std:c++17 /EHsc /W4 /permissive- /utf-8 /Od ^
//      /D_CRT_SECURE_NO_WARNINGS /Idil\compiler ^
//      tests\regress\compiler-1018-p2\shader_gles_harness.cpp ^
//      dil\compiler\dil_glsl_subset.cpp ^
//      /Febuild\p2fix-shader\gles_harness.exe /Fobuild\p2fix-shader\
//
// Usage:
//   gles_harness [--wrap <dir>] <file.dil|file.glsl>...
//
// A .dil file is scanned for `fragment { ... }` and `vertex { ... }` blocks
// (plain brace matching, comments skipped); anything else is one fragment
// text. Each block runs effect_interface() / effect_interface_vertex() and
// then glsl_to_gles(), and the re-emitted GLSL is printed. With --wrap, the
// text each GL dialect would compile -- the preamble, dil_gl.cpp's prelude,
// effect_gl_text()'s #defines and the writer's output -- is also written to
// <dir> as <case>_<n>.{es.frag,core.frag,es.vert,core.vert}, ready for a
// validator (glslc -fsyntax-only, glslangValidator).

#include "dil_glsl_subset.h"

#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

using namespace dilc::glsl;

namespace {

// dil/render/dil_gl.cpp's preludes, copied for the probe (kCustomPrelude at
// ~line 714, kCustomVertexPrelude/Tail at ~line 878). Keep in step by hand;
// this file is a review tool, not part of a build.
const char* kCustomPrelude =
    "uniform sampler2D uTex;\n"
    "uniform sampler2D uTex1;\n"
    "uniform sampler2D uTex2;\n"
    "uniform sampler2D uTex3;\n"
    "uniform highp vec4 uU[4];\n"
    "in highp vec2 vUV;\n"
    "in lowp  vec4 vCol;\n"
    "out lowp vec4 fColor;\n"
    "#define source uTex\n"
    "#define dil_TexCoord0 vUV\n"
    "#define dil_Opacity (1.0)\n"
    "#define u0 (uU[0].x)\n"
    "#define u1 (uU[0].y)\n"
    "#define u2 (uU[0].z)\n"
    "#define u3 (uU[0].w)\n"
    "#define u4 (uU[1].x)\n"
    "#define u5 (uU[1].y)\n"
    "#define u6 (uU[1].z)\n"
    "#define u7 (uU[1].w)\n";

const char* kCustomVertexPrelude =
    "uniform highp mat4 dil_Matrix;\n"
    "uniform highp vec4 uU[4];\n"
    "layout(location = 0) in vec2 aPos;\n"
    "layout(location = 1) in vec2 aUV;\n"
    "layout(location = 2) in vec4 aCol;\n"
    "out highp vec2 vUV;\n"
    "out lowp  vec4 vCol;\n"
    "#define dil_TexCoord0 vUV\n"
    "#define dil_Opacity (1.0)\n"
    "#define u0 (uU[0].x)\n"
    "#define u1 (uU[0].y)\n"
    "#define u2 (uU[0].z)\n"
    "#define u3 (uU[0].w)\n"
    "#define u4 (uU[1].x)\n"
    "#define u5 (uU[1].y)\n"
    "#define u6 (uU[1].z)\n"
    "#define u7 (uU[1].w)\n"
    "highp vec4 dil_Vertex;\n"
    "highp vec2 dil_MultiTexCoord0;\n"
    "#define main dil_user_main\n";

const char* kCustomVertexTail =
    "\n#undef main\n"
    "void main()\n"
    "{\n"
    "    dil_Vertex = vec4(aPos, 0.0, 1.0);\n"
    "    dil_MultiTexCoord0 = aUV;\n"
    "    vUV = aUV;\n"
    "    vCol = aCol;\n"
    "    dil_user_main();\n"
    "}\n";

struct Block
{
    bool        vertex = false;
    std::string text;
};

// `fragment { ... }` / `vertex { ... }` blocks of a .dil, by brace matching
// with comments skipped. Good enough for the shader corpus.
std::vector<Block> blocks_of(const std::string& s)
{
    std::vector<Block> out;
    for (size_t i = 0; i + 1 < s.size(); ++i)
    {
        if (s[i] == '/' && s[i + 1] == '/')
        {
            i = s.find('\n', i);
            if (i == std::string::npos)
                break;
            continue;
        }
        if (s[i] == '/' && s[i + 1] == '*')
        {
            i = s.find("*/", i + 2);
            if (i == std::string::npos)
                break;
            ++i;
            continue;
        }
        if (!isalpha((unsigned char)s[i]) || (i && (isalnum((unsigned char)s[i - 1]) || s[i - 1] == '_')))
            continue;
        bool vertex = false;
        size_t j = i;
        if (s.compare(i, 8, "fragment") == 0)
            j = i + 8;
        else if (s.compare(i, 6, "vertex") == 0)
        {
            j = i + 6;
            vertex = true;
        }
        else
            continue;
        while (j < s.size() && (s[j] == ' ' || s[j] == '\t' || s[j] == '\n' || s[j] == '\r'))
            ++j;
        if (j >= s.size() || s[j] != '{')
            continue;
        int    d     = 0;
        size_t start = j + 1, end = std::string::npos;
        for (size_t k = j; k < s.size(); ++k)
        {
            if (s[k] == '/' && k + 1 < s.size() && s[k + 1] == '/')
            {
                k = s.find('\n', k);
                if (k == std::string::npos)
                    break;
                continue;
            }
            if (s[k] == '{')
                ++d;
            else if (s[k] == '}' && --d == 0)
            {
                end = k;
                break;
            }
        }
        if (end == std::string::npos)
            break;
        out.push_back({ vertex, s.substr(start, end - start) });
        i = end;
    }
    return out;
}

std::string stem_of(const std::string& path)
{
    size_t a = path.find_last_of("/\\");
    a        = a == std::string::npos ? 0 : a + 1;
    size_t b = path.rfind('.');
    if (b == std::string::npos || b < a)
        b = path.size();
    return path.substr(a, b - a);
}

} // namespace

int main(int argc, char** argv)
{
    std::string wrap_dir;
    std::vector<std::string> files;
    for (int i = 1; i < argc; ++i)
    {
        if (!strcmp(argv[i], "--wrap") && i + 1 < argc)
            wrap_dir = argv[++i];
        else
            files.push_back(argv[i]);
    }
    if (files.empty())
    {
        fprintf(stderr, "usage: gles_harness [--wrap <dir>] <file.dil|file.glsl>...\n");
        return 2;
    }

    int failures = 0, emitted = 0;
    for (const std::string& path : files)
    {
        std::ifstream f(path, std::ios::binary);
        if (!f)
        {
            fprintf(stderr, "%s: cannot read\n", path.c_str());
            ++failures;
            continue;
        }
        std::stringstream ss;
        ss << f.rdbuf();
        const std::string text = ss.str();

        std::vector<Block> blocks;
        if (path.size() > 4 && path.compare(path.size() - 4, 4, ".dil") == 0)
            blocks = blocks_of(text);
        else
            blocks.push_back({ false, text });
        if (blocks.empty())
        {
            printf("== %s: no shader blocks\n", path.c_str());
            continue;
        }

        int n = 0;
        for (const Block& b : blocks)
        {
            ++n;
            EffectIface iface;
            std::string stripped, err;
            const bool  iface_ok = b.vertex ? effect_interface_vertex(b.text, iface, stripped, err)
                                            : effect_interface(b.text, iface, stripped, err);
            if (!iface_ok)
            {
                printf("== %s #%d (%s): interface error: %s\n", path.c_str(), n,
                       b.vertex ? "vertex" : "fragment", err.c_str());
                ++failures;
                continue;
            }
            const GlesResult r = glsl_to_gles(stripped, &iface, b.vertex);
            if (!r.ok)
            {
                printf("== %s #%d (%s): ERROR %s\n", path.c_str(), n, b.vertex ? "vertex" : "fragment",
                       r.error.c_str());
                ++failures;
                continue;
            }
            ++emitted;
            printf("== %s #%d (%s) ok\n%s", path.c_str(), n, b.vertex ? "vertex" : "fragment",
                   r.source.c_str());
            if (!wrap_dir.empty())
            {
                const std::string body = effect_gl_text(iface, r.source);
                const std::string stem = wrap_dir + "/" + stem_of(path) + "_" + std::to_string(n);
                struct V { const char* suffix; std::string text; };
                const std::string es   = "#version 300 es\nprecision highp float;\n";
                const std::string core = "#version 330 core\n";
                const V vs[] = {
                    { b.vertex ? ".es.vert" : ".es.frag",
                      es + (b.vertex ? kCustomVertexPrelude : kCustomPrelude) + body +
                          (b.vertex ? kCustomVertexTail : "") },
                    { b.vertex ? ".core.vert" : ".core.frag",
                      core + (b.vertex ? kCustomVertexPrelude : kCustomPrelude) + body +
                          (b.vertex ? kCustomVertexTail : "") },
                };
                for (const V& v : vs)
                {
                    std::ofstream o(stem + v.suffix, std::ios::binary);
                    o << v.text;
                }
            }
        }
    }
    printf("== %d block(s) emitted, %d failure(s)\n", emitted, failures);
    return failures ? 1 : 0;
}
