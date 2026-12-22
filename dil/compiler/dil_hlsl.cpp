#include "dil_hlsl.h"
#include "dil_glsl_subset.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#ifdef _WIN32
#include <process.h>
#else
#include <unistd.h>
#define _getpid getpid
#endif
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <vector>

namespace dilc {

namespace {

using glsl::T;
using glsl::Tk;
using glsl::tokenize;

// GLSL's type names in HLSL.
const std::map<std::string, std::string>& renames()
{
    static const std::map<std::string, std::string> m = {
        { "vec2", "float2" },   { "vec3", "float3" },   { "vec4", "float4" },
        { "ivec2", "int2" },    { "ivec3", "int3" },    { "ivec4", "int4" },
        { "uvec2", "uint2" },   { "uvec3", "uint3" },   { "uvec4", "uint4" },
        { "bvec2", "bool2" },   { "bvec3", "bool3" },   { "bvec4", "bool4" },
    };
    return m;
}

// A call of a built-in, by what the tree resolved it to (glsl::TokenFact):
// the HLSL intrinsic or prelude helper. Keyed by the CALL, not by the word,
// so a variable that happens to be called `mix` or `mod` keeps its name
// (dilc review 2026-10-19).
std::string hlsl_builtin(const glsl::TokenFact& f)
{
    static const std::map<std::string, std::string> m = {
        { "mix", "lerp" },      { "fract", "frac" },    { "mod", "dil_mod" },
        { "inversesqrt", "rsqrt" }, { "dFdx", "ddx" },  { "dFdy", "ddy" },
        // fxc's fma() needs SM 5 and doubles; mad() is the SM 4 spelling
        // (dilc review 2026-10-18).
        { "fma", "mad" },
        // dilc review 2026-10-19
        // Direct3D's round rounds halves to even, but fxc folds round() of a
        // constant with halves away from zero: roundEven(2.5) was 3 when
        // written with numbers and 2 with a uniform (review 2026-11-12e).
        { "roundEven", "dil_roundeven" },
        // fxc loses a product of step()s made in a loop it unrolls: with
        // `float v = 0.7; for (...) v *= step(uv.x, 0.5);` it wrote the
        // constant 0.7 -- the same for a step() of the variable itself, and
        // at every optimisation level. Written as a comparison turned into a
        // number, the same loop compiles right (review 2026-11-12e).
        { "step", "dil_step" },
        { "floatBitsToInt", "asint" }, { "floatBitsToUint", "asuint" },
        { "intBitsToFloat", "asfloat" }, { "uintBitsToFloat", "asfloat" },
        { "asinh", "dil_asinh" }, { "acosh", "dil_acosh" }, { "atanh", "dil_atanh" },
    };
    // HLSL's sign() returns an int: sign(d) / 2 divided as integers on D3D
    // only. The float overloads go through a helper that casts back.
    if (f.name == "sign" && f.arg.base == glsl::Base::Float)
        return "dil_sign";
    // normalize() of a float: valid GLSL, x / |x|.
    if (f.name == "normalize" && f.arg.n == 1)
        return "dil_normalize";
    auto it = m.find(f.name);
    return it != m.end() ? it->second : f.name;
}

// HLSL's sized type names (float4, int2x3, min16float2, ...): an identifier
// spelled like one is refused by fxc where GLSL takes it (X3005).
bool hlsl_sized_type(const std::string& n)
{
    static const char* const scalars[] = { "float", "half", "double", "int", "uint", "bool", "dword",
                                           "min16float", "min10float", "min16int", "min12int", "min16uint" };
    for (const char* sc : scalars)
    {
        const size_t k = strlen(sc);
        if (n.size() <= k || n.compare(0, k, sc) != 0)
            continue;
        const std::string rest = n.substr(k);
        if ((rest.size() == 1 && rest[0] >= '1' && rest[0] <= '4') ||
            (rest.size() == 3 && rest[0] >= '1' && rest[0] <= '4' && rest[1] == 'x' && rest[2] >= '1' && rest[2] <= '4'))
            return true;
    }
    return false;
}

const std::set<std::string>& dropped()
{
    static const std::set<std::string> s = { "lowp", "mediump", "highp" };
    return s;
}

// Names HLSL reserves that GLSL lets a shader use for its own things.
const std::set<std::string>& hlsl_reserved()
{
    static const std::set<std::string> s = {
        "sample", "half", "linear", "centroid", "point", "line", "triangle", "vector", "matrix", "sampler",
        "string", "interface", "shared", "groupshared", "precise", "register", "packoffset", "row_major",
        "column_major", "dword", "snorm", "unorm", "volatile", "typedef", "technique", "pass", "export",
        "extern", "namespace", "class", "template", "this", "new", "delete", "cbuffer", "tbuffer", "buffer",
        "inline", "target", "nointerpolation", "noperspective", "texture", "Texture2D",
        "SamplerState", "float2x2", "float3x3", "float4x4", "asm", "compile", "decl", "double", "auto",
        "frac", "lerp", "rsqrt", "saturate", "ddx", "ddy", "fmod", "atan2", "mul", "transpose", "determinant",
        "static",
        // fxc refuses these as names too (hlsl_keyword_sweep.py, dilc review
        // 2026-10-19)
        "AppendStructuredBuffer", "asm_fragment", "BlendState", "Buffer", "ByteAddressBuffer",
        "compile_fragment", "CompileShader", "ComputeShader", "ConsumeStructuredBuffer",
        "DepthStencilState", "DepthStencilView", "DomainShader", "fxgroup", "GeometryShader",
        "HullShader", "InputPatch", "lineadj", "LineStream", "NULL", "OutputPatch", "pixelfragment",
        "PixelShader", "PointStream", "RasterizerState", "RenderTargetView", "RWBuffer",
        "RWByteAddressBuffer", "RWStructuredBuffer", "RWTexture1D", "RWTexture1DArray", "RWTexture2D",
        "RWTexture2DArray", "RWTexture3D", "SamplerComparisonState", "stateblock", "stateblock_state",
        "StructuredBuffer", "technique10", "technique11", "Texture1D", "Texture1DArray", "Texture2DArray",
        "Texture2DMS", "Texture2DMSArray", "Texture3D", "TextureCube", "TextureCubeArray", "triangleadj",
        "TriangleStream", "vertexfragment", "VertexShader", "catch", "const_cast", "dynamic_cast",
        "explicit", "friend", "mutable", "operator", "private", "protected", "reinterpret_cast",
        "signed", "sizeof", "static_cast", "throw", "try", "typename", "virtual",
        "min16float", "min10float", "min16int", "min12int", "min16uint",
        // the intrinsics a translated call becomes: a variable of the name
        // would hide them
        "mad", "round", "asint", "asuint", "asfloat", "all", "any", "clip", "fwidth", "modf",
        // what the preludes (hlsl_program, hlsl_vertex_program) declare: a
        // shader's own `uTex` was a redefinition, a local `uU` captured u0's
        // #define (dilc review 2026-10-19)
        "uProj", "uFlags", "uEffect", "uColor", "uOffset", "uU", "uTex", "uTex1", "uTex2", "uTex3",
        "uSamp", "Frame", "EffectVS", "VSIn", "VSOut", "ps_custom", "vs_custom",
    };
    return s;
}

// Whether a name of the shader's own must be renamed on its way to fxc.
// Case-insensitive for the words fxc reads in any casing (`PixelShader`,
// `pixelshader`, `PIXELSHADER`).
bool hlsl_needs_rename(const std::string& w)
{
    if (hlsl_reserved().count(w) || hlsl_sized_type(w))
        return true;
    std::string lw;
    for (char c : w)
        lw += (char)tolower((unsigned char)c);
    static const std::set<std::string> any_case = { "pixelshader", "vertexshader", "computeshader",
                                                    "geometryshader", "hullshader", "domainshader",
                                                    "stateblock", "technique", "pass", "compile" };
    return any_case.count(lw) != 0;
}

bool is_type_word(const std::string& w)
{
    static const std::set<std::string> t = { "float", "int", "uint", "bool", "void", "vec2", "vec3", "vec4", "ivec2",
                                             "ivec3", "ivec4", "uvec2", "uvec3", "uvec4", "bvec2", "bvec3", "bvec4",
                                             "const" };
    return t.count(w) != 0;
}

} // namespace

namespace {

// `do B while (c);` at `r` in `source`, written as
//   for (bool dil_fN = true; ; dil_fN = false) { if (!dil_fN) { if (!(c)) break; } B }
// -- the same passes in the same order, the condition asked before every pass
// but the first, and a `continue` in B going to it through the step. That is
// GLSL as much as HLSL, so the text goes through the whole rewrite again. The
// lines stay where they were: the condition moves up without its line ends,
// and leaves them behind.
std::string lower_do_while(const std::string& source, const glsl::DoLoopRange& r, int n)
{
    const std::string name = "dil_f" + std::to_string(n);
    // The condition on one line and without its comments (a `//` one would
    // take the rest of the line it moves to); its line ends stay behind.
    std::string cond, left;
    for (const Tk& t : tokenize(source.substr(r.cond_begin, r.cond_end - r.cond_begin)))
    {
        if (t.kind == T::Comment || t.kind == T::Space)
        {
            for (char c : t.text)
                if (c == '\n' || c == '\r')
                    left += c;
            cond += ' ';
        }
        else
            cond += t.text;
    }
    std::string out = source.substr(0, r.do_pos);
    out += "for (bool " + name + " = true; ; " + name + " = false) { if (!" + name + ") { if (!" + cond + ") break; } ";
    out += source.substr(r.do_pos + 2, r.while_pos - (r.do_pos + 2));
    out += " }";
    out += left;
    out += source.substr(r.semi_pos + 1);
    return out;
}

HlslResult to_hlsl(const std::string& source, const glsl::EffectIface* iface, bool vertex, int round);

} // namespace

HlslResult glsl_to_hlsl(const std::string& source, const glsl::EffectIface* iface, bool vertex)
{
    return to_hlsl(source, iface, vertex, 0);
}

namespace {

HlslResult to_hlsl(const std::string& source, const glsl::EffectIface* iface, bool vertex, int round)
{
    HlslResult      res;
    std::vector<Tk> tk = tokenize(source);

    // What is outside the subset is the shared front end's to say, and it says
    // the same thing to the SPIR-V emitter (dil_glsl_subset.h). The whole of
    // it runs -- parse(), not check_subset() alone -- so what only a tree can
    // see (arrays, `v[i] = x`, `break` outside a loop, redeclaring fColor) is
    // refused here exactly as a Linux build refuses it, instead of passing
    // through to fxc or to the driver. The rewrite below stays token-based,
    // but it keeps the tree's one typed fact: where a whole-vector == / != is.
    // Since 2026-10-19 also what each call resolved to, how a literal reads
    // and the text a few ranges need around them (glsl::TokenFact/TokenWrap).
    glsl::Options o;
    o.iface     = iface;
    o.own_names = round > 0;
    glsl::ParseResult checked = glsl::parse(source, o, vertex);
    if (!checked.ok)
    {
        res.error = checked.error;
        return res;
    }
    // A do-while fxc would compile wrongly (glsl::DoLoopRange): one is written
    // as a `for` and the text read again, until none is left.
    if (!checked.do_loops.empty())
        return to_hlsl(lower_do_while(source, checked.do_loops.front(), round + 1), iface, vertex, round + 1);
    const std::vector<glsl::VecCompare>& vec_cmps = checked.vec_compares;
    std::map<size_t, const glsl::TokenFact*> facts;
    // Where the left side of an unsigned `/=` or `%=` starts in the source,
    // and where what was written for it starts in `out` (it is written again
    // as the first argument of dil_udiv / dil_umod).
    std::map<size_t, size_t> left_sides;
    for (const glsl::TokenFact& f : checked.facts)
    {
        facts[f.pos] = &f;
        if (f.kind == glsl::TokenFact::UDivAssign)
            left_sides[(size_t)f.value] = 0;
    }

    // A shader's own function keeps its name unless HLSL needs another: one
    // spelled like a GLSL built-in (`mod`, `noise`...: the HLSL prelude has
    // dil_mod, and the built-in's call is translated by name), like a
    // variable of the shader's (`float noise = noise(uv);` is valid GLSL,
    // fxc's X3005), or like an HLSL word. dil_ is the user's no-go prefix,
    // so dil_u_ collides with nothing.
    std::set<std::string> var_names;
    for (const glsl::Var& v : checked.shader.vars)
        var_names.insert(v.name);
    auto fn_name = [&](const glsl::Func* f) -> std::string {
        if (f == checked.shader.main)
            return "dil_shader_main";
        if (glsl::is_builtin_function_name(f->name) || var_names.count(f->name) || hlsl_needs_rename(f->name) ||
            is_type_word(f->name))
            return "dil_u_" + f->name;
        return f->name;
    };

    std::string out;
    int         depth       = 0;       // {} nesting
    std::vector<bool> closers;         // per open '(': whether a wrapper paren closes with it
    bool        extra_next  = false;   // the next '(' opens the argument of a cast we wrapped
    bool        stmt_start  = true;    // at depth 0: the next word begins a declaration
    size_t      n           = tk.size();

    auto next_real = [&](size_t from) -> size_t {
        while (from < n && (tk[from].kind == T::Space || tk[from].kind == T::Comment))
            ++from;
        return from;
    };

    // `dil_Matrix * x` is mul(dil_Matrix, x): the closing
    // parenthesis goes after the token that ends x, whichever branch emits it.
    std::vector<int> closes_after(n + 1, 0);

    // GLSL's whole-vector == / != gives ONE bool; HLSL's operator compares per
    // component, and fxc then truncates `bool2` to its .x with only a warning
    // -- a silently wrong pixel (dilc review pass 2, 2026-10-18). The front
    // end recorded each one's byte range; here `a == b` is wrapped as
    // all(a == b), `a != b` as any(a != b), before any renaming moves bytes.
    std::vector<std::string> open_before(n);
    std::vector<std::string> text_after(n + 1);   // a TokenWrap's close, before any counted ")"
    // The token that starts at byte `b`, and the one that ends at `e` (n when
    // none): tokens are in byte order, so a binary search, not a scan per
    // range (dilc review 2026-10-19: a scan per compare was quadratic).
    auto starting_at = [&](size_t b) -> size_t {
        size_t lo = 0, hi = n;
        while (lo < hi)
        {
            const size_t mid = (lo + hi) / 2;
            if (tk[mid].pos < b)
                lo = mid + 1;
            else
                hi = mid;
        }
        return lo < n && tk[lo].pos == b ? lo : n;
    };
    auto ending_at = [&](size_t e) -> size_t {
        size_t lo = 0, hi = n;
        while (lo < hi)
        {
            const size_t mid = (lo + hi) / 2;
            if (tk[mid].pos + tk[mid].text.size() < e)
                lo = mid + 1;
            else
                hi = mid;
        }
        return lo < n && tk[lo].pos + tk[lo].text.size() == e ? lo : n;
    };
    for (const glsl::VecCompare& c : vec_cmps)
    {
        const size_t b = starting_at(c.begin), e = ending_at(c.end);
        if (b < n)
            open_before[b] += c.eq ? "all(" : "any(";
        if (e < n)
            ++closes_after[e];
    }
    // Two ranges that start (or end) at one token nest: the wider opens first
    // and closes last, whichever the parser recorded first (an operand kept
    // from folding inside a partly consumed constructor argument).
    std::vector<const glsl::TokenWrap*> by_open, by_close;
    for (const glsl::TokenWrap& w : checked.wraps)
    {
        by_open.push_back(&w);
        by_close.push_back(&w);
    }
    std::stable_sort(by_open.begin(), by_open.end(), [](const glsl::TokenWrap* x, const glsl::TokenWrap* y) {
        return x->begin != y->begin ? x->begin < y->begin : x->end > y->end;
    });
    std::stable_sort(by_close.begin(), by_close.end(), [](const glsl::TokenWrap* x, const glsl::TokenWrap* y) {
        return x->end != y->end ? x->end < y->end : x->begin > y->begin;
    });
    for (const glsl::TokenWrap* w : by_open)
    {
        const size_t b = starting_at(w->begin);
        if (b < n)
            open_before[b] += w->open;
    }
    for (const glsl::TokenWrap* w : by_close)
    {
        const size_t e = ending_at(w->end);
        if (e < n)
            text_after[e] += w->close;
    }
    // What is owed after the tokens before `upto`. A cursor: every close is
    // recorded at or after the token being written, so nothing behind it
    // needs a second look (the old rescan of every earlier token made the
    // rewrite quadratic -- 5 s for 84 k tokens; dilc review 2026-10-19).
    size_t flushed = 0;
    size_t paren_run_end  = 0;   // the token after the run of `(` being written
    int    paren_run_left = 0;   // how many of the run's `(` are still to come
    auto flush_closes = [&](size_t upto) {
        for (; flushed < upto && flushed < n; ++flushed)
        {
            out += text_after[flushed];
            text_after[flushed].clear();
            while (closes_after[flushed] > 0)
            {
                out += ")";
                --closes_after[flushed];
            }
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
        // A leading unary sign binds tighter than the product, so it is part
        // of the operand: closing before it made `mul(dil_Matrix, -) v` out of
        // `dil_Matrix * -v` (dilc review 2026-10-18).
        while (e < n && tk[e].kind == T::Punct &&
               (tk[e].text == "-" || tk[e].text == "+" || tk[e].text == "!"))
            e = next_real(e + 1);
        if (e < n && tk[e].text == "(")
            e = match(e, "(", ")");
        else
        {
            const size_t nx = next_real(e + 1);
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
        if (!open_before[i].empty())
            out += open_before[i];
        const Tk& t = tk[i];
        if (!left_sides.empty())
            if (auto m = left_sides.find(t.pos); m != left_sides.end())
                m->second = out.size();

        if (t.kind == T::Space || t.kind == T::Comment)
        {
            out += t.text;
            continue;
        }
        if (t.kind == T::Preproc)
        {
            // Only #version and #extension reach here (the front end refuses
            // the rest), and they belong to GLSL alone.
            continue;
        }
        // `(dil_Matrix) * x` -- under ANY number of parentheses, `((dil_Matrix))`
        // too (dilc review pass 2, 2026-10-18): parse-legal, and the
        // ident-keyed rewrite below cannot see it -- fxc then multiplies
        // element-wise or refuses. The parens are dropped and mul() written.
        // A run of `(` is scanned once, from its first: the ones inside it
        // reach the same token (100 000 nested parentheses took 16 s, dilc
        // review 2026-10-19).
        if (t.kind == T::Punct && t.text == "(")
        {
            if (i >= paren_run_end)
            {
                size_t k     = i;
                int    count = 0;
                while (k < n && tk[k].kind == T::Punct && tk[k].text == "(")
                {
                    ++count;
                    k = next_real(k + 1);
                }
                paren_run_end  = k;
                paren_run_left = count;
            }
            const size_t k     = paren_run_end;   // the token after the run
            const int    opens = paren_run_left--;   // the `(`s from this one to k
            if (k < n && tk[k].kind == T::Ident && tk[k].text == "dil_Matrix")
            {
                size_t q      = next_real(k + 1);
                int    closed = 0;
                while (closed < opens && q < n && tk[q].kind == T::Punct && tk[q].text == ")")
                {
                    ++closed;
                    q = next_real(q + 1);
                }
                if (closed == opens && q < n && tk[q].kind == T::Punct && tk[q].text == "*" &&
                    next_real(q + 1) < n)
                {
                    out += "mul(dil_Matrix, ";
                    ++closes_after[operand_end(next_real(q + 1))];
                    i = q;   // the operand itself is emitted by the iterations that follow
                    continue;
                }
            }
        }

        // An int literal spelled past INT_MAX (0xFFFFFFFF): GLSL's int is the
        // bit pattern, fxc's a uint, so the value is written out.
        if (t.kind == T::Number)
        {
            auto f = facts.find(t.pos);
            if (f != facts.end() && f->second->kind == glsl::TokenFact::IntLit)
            {
                const long long v = f->second->value;
                out += v == -2147483648LL ? std::string("(-2147483647 - 1)") : "(" + std::to_string(v) + ")";
                continue;
            }
        }

        if (t.kind == T::Number || t.kind == T::Punct)
        {
            if (t.kind == T::Punct)
            {
                if (t.text == "{")
                {
                    ++depth;
                    stmt_start = false;
                }
                else if (t.text == "}")
                {
                    --depth;
                    if (depth == 0)
                        stmt_start = true;
                }
                else if (t.text == "(")
                {
                    closers.push_back(extra_next);
                    extra_next = false;
                }
                else if (t.text == ")")
                {
                    const bool extra = !closers.empty() && closers.back();
                    if (!closers.empty())
                        closers.pop_back();
                    out += extra ? "))" : ")";
                    continue;
                }
                else if (t.text == ";" && depth == 0)
                    stmt_start = true;
                else if (t.text == "/" || t.text == "%")
                {
                    // An unsigned division goes through dil_udiv / dil_umod
                    // (glsl::TokenFact::UDivComma has the rest).
                    auto f = facts.find(t.pos);
                    if (f != facts.end() && f->second->kind == glsl::TokenFact::UDivComma)
                    {
                        out += ",";
                        continue;
                    }
                    if (f != facts.end() && f->second->kind == glsl::TokenFact::UDivAssign)
                    {
                        std::string left = out.substr(left_sides[(size_t)f->second->value]);
                        while (!left.empty() && (left.back() == ' ' || left.back() == '\t' || left.back() == '\n' ||
                                                 left.back() == '\r'))
                            left.pop_back();
                        out += "= " + f->second->name + left + ", ";
                        if (i + 1 < n && tk[i + 1].kind == T::Punct && tk[i + 1].text == "=")
                            ++i;   // the `=` of `/=`
                        continue;
                    }
                }
            }
            out += t.text;
            continue;
        }

        // An identifier.
        const std::string& w = t.text;

        if (dropped().count(w))
            continue;   // precision qualifiers mean nothing in HLSL

        // After `.`: a swizzle (the subset has no structs), never a name --
        // a uniform called `r` or a reserved word must not rewrite `c.r`
        // (dilc review 2026-10-19) -- and HLSL has no s/t/p/q set: `.st` is
        // `.xy` (fxc's X3018 otherwise).
        {
            size_t b = i;
            while (b > 0 && (tk[b - 1].kind == T::Space || tk[b - 1].kind == T::Comment))
                --b;
            if (b > 0 && tk[b - 1].kind == T::Punct && tk[b - 1].text == ".")
            {
                static const std::string kStpq = "stpq";
                std::string s = w;
                if (s.find_first_not_of(kStpq) == std::string::npos)
                    for (char& c : s)
                        c = "xyzw"[kStpq.find(c)];
                out += s;
                continue;
            }
        }

        // What the tree resolved this name to: a call of a built-in (by the
        // overload it picked) or the shader's own function.
        if (auto f = facts.find(t.pos); f != facts.end())
        {
            if (f->second->kind == glsl::TokenFact::UserFn)
            {
                out += fn_name(f->second->fn);
                continue;
            }
            if (f->second->kind == glsl::TokenFact::Builtin)
            {
                out += hlsl_builtin(*f->second);
                continue;
            }
        }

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
        }

        if (w == "precision")
        {
            // `precision mediump float;` -- the whole statement goes.
            while (i < n && !(tk[i].kind == T::Punct && tk[i].text == ";"))
                ++i;
            continue;
        }

        // The shader's own numbers: n floats of the block.
        if (iface)
        {
            bool done = false;
            for (const glsl::EffectUniform& u : iface->uniforms)
                if (w == u.name)
                {
                    out += "(uU[" + std::to_string(u.offset / 4) + "].";
                    for (int k = 0; k < u.n; ++k)
                        out += "xyzw"[u.offset % 4 + k];
                    out += ")";
                    done = true;
                    break;
                }
            if (done)
                continue;
        }

        // texture(source, uv) / texture2D(source, uv)
        if (w == "texture" || w == "texture2D")
        {
            const size_t open = next_real(i + 1);
            const size_t arg  = open < n ? next_real(open + 1) : n;
            const size_t comma = arg < n ? next_real(arg + 1) : n;
            // One of the shader's own samplers is dil_tex<slot>.
            std::string fn = "dil_tex(";
            if (iface && arg < n)
                for (const glsl::EffectSampler& s : iface->samplers)
                    if (tk[arg].text == s.name)
                        fn = "dil_tex" + std::to_string(s.slot) + "(";
            out += fn;
            i = comma;   // skips `( source ,`
            closers.push_back(false);
            continue;
        }

        // atan with two arguments is atan2.
        if (w == "atan")
        {
            const size_t open = next_real(i + 1);
            if (open < n && tk[open].text == "(")
            {
                int    d = 0, commas = 0;
                size_t j = open;
                for (; j < n; ++j)
                {
                    if (tk[j].kind != T::Punct)
                        continue;
                    if (tk[j].text == "(" || tk[j].text == "[")
                        ++d;
                    else if (tk[j].text == ")" || tk[j].text == "]")
                    {
                        if (--d == 0)
                            break;
                    }
                    else if (tk[j].text == "," && d == 1)
                        ++commas;
                }
                out += commas >= 1 ? "atan2" : "atan";
                continue;
            }
        }

        // vec3(x), float(x): HLSL has no one-argument constructor, but a cast does
        // the same (a scalar spreads over the vector). Wrapped in parentheses so
        // what follows -- `.x`, an operator -- binds as it did.
        if (is_type_word(w) && w != "void" && w != "const")
        {
            const size_t open = next_real(i + 1);
            if (open < n && tk[open].text == "(")
            {
                int    d = 0, commas = 0;
                size_t j = open;
                for (; j < n; ++j)
                {
                    if (tk[j].kind != T::Punct)
                        continue;
                    if (tk[j].text == "(" || tk[j].text == "[")
                        ++d;
                    else if (tk[j].text == ")" || tk[j].text == "]")
                    {
                        if (--d == 0)
                            break;
                    }
                    else if (tk[j].text == "," && d == 1)
                        ++commas;
                }
                auto ren = renames().find(w);
                const std::string ty = ren != renames().end() ? ren->second : w;
                if (commas == 0 && j > open + 1)   // `float(x)` and the rest are casts too
                {
                    out += "((" + ty + ")";
                    extra_next = true;
                    continue;
                }
            }
        }

        // A global variable is a compile-time constant in GLSL; in HLSL it would
        // be a uniform read from the constant buffer, so it is made static.
        if (depth == 0 && stmt_start && closers.empty() && is_type_word(w) && w != "void")
        {
            size_t j = i;
            bool   is_var = false;
            for (; j < n; ++j)
            {
                if (tk[j].kind != T::Punct)
                    continue;
                if (tk[j].text == "(" || tk[j].text == "{")
                    break;
                if (tk[j].text == ";" || tk[j].text == "=" || tk[j].text == "[")
                {
                    is_var = true;
                    break;
                }
            }
            if (is_var)
                out += "static ";
            stmt_start = false;
        }
        else if (depth == 0 && stmt_start)
        {
            stmt_start = false;
        }

        auto it = renames().find(w);
        if (it != renames().end())
        {
            out += it->second;
            continue;
        }
        // A name of the shader's own that HLSL keeps for itself. dil_r_: the
        // user cannot start a name with dil_, so the new one is free (`_g`
        // as a suffix collided with a shader's own `sample_g`).
        if (hlsl_needs_rename(w))
        {
            out += "dil_r_" + w;
            continue;
        }
        out += w;
    }

    flush_closes(n);
    res.ok   = true;
    res.body = out;
    return res;
}

} // namespace

//-----------------------------------------------------------------------------
// The program around it
//-----------------------------------------------------------------------------

// The helpers a translated built-in call may name (hlsl_builtin()), in both
// stages' preludes (dilc review 2026-10-19). fxc drops what is not called.
static const char* const kHelpers =
    // An integer constant handed through, so that fxc's front end does not
    // fold the operation it is in (Parser::keep_from_folding()).
    "int   dil_keep_i1(int x)   { return x; }\n"
    "int2  dil_keep_i2(int2 x)  { return x; }\n"
    "int3  dil_keep_i3(int3 x)  { return x; }\n"
    "int4  dil_keep_i4(int4 x)  { return x; }\n"
    "uint  dil_keep_u1(uint x)  { return x; }\n"
    "uint2 dil_keep_u2(uint2 x) { return x; }\n"
    "uint3 dil_keep_u3(uint3 x) { return x; }\n"
    "uint4 dil_keep_u4(uint4 x) { return x; }\n"
    // Unsigned division without a dividend past 2^31 (Parser::unsigned_division()):
    // half the number divided, doubled, and the remainder settled.
    "uint  dil_udiv(uint a, uint b)   { uint  q = ((a >> 1) / b) << 1; uint  r = a - q * b; return r >= b ? q + 1u : q; }\n"
    "uint2 dil_udiv(uint2 a, uint2 b) { uint2 q = ((a >> 1) / b) << 1; uint2 r = a - q * b; return r >= b ? q + 1u : q; }\n"
    "uint3 dil_udiv(uint3 a, uint3 b) { uint3 q = ((a >> 1) / b) << 1; uint3 r = a - q * b; return r >= b ? q + 1u : q; }\n"
    "uint4 dil_udiv(uint4 a, uint4 b) { uint4 q = ((a >> 1) / b) << 1; uint4 r = a - q * b; return r >= b ? q + 1u : q; }\n"
    "uint  dil_umod(uint a, uint b)   { uint  q = ((a >> 1) / b) << 1; uint  r = a - q * b; return r >= b ? r - b : r; }\n"
    "uint2 dil_umod(uint2 a, uint2 b) { uint2 q = ((a >> 1) / b) << 1; uint2 r = a - q * b; return r >= b ? r - b : r; }\n"
    "uint3 dil_umod(uint3 a, uint3 b) { uint3 q = ((a >> 1) / b) << 1; uint3 r = a - q * b; return r >= b ? r - b : r; }\n"
    "uint4 dil_umod(uint4 a, uint4 b) { uint4 q = ((a >> 1) / b) << 1; uint4 r = a - q * b; return r >= b ? r - b : r; }\n"
    // roundEven(): a half goes to the even neighbour whichever way round()
    // takes it -- twice the rounding of half the number, which is no tie.
    "float  dil_roundeven(float x)  { return frac(abs(x)) == 0.5 ? 2.0 * round(x * 0.5) : round(x); }\n"
    "float2 dil_roundeven(float2 x) { return frac(abs(x)) == 0.5 ? 2.0 * round(x * 0.5) : round(x); }\n"
    "float3 dil_roundeven(float3 x) { return frac(abs(x)) == 0.5 ? 2.0 * round(x * 0.5) : round(x); }\n"
    "float4 dil_roundeven(float4 x) { return frac(abs(x)) == 0.5 ? 2.0 * round(x * 0.5) : round(x); }\n"
    // step(): 0 below the edge, else 1 (and so 1 for a NaN, as GLSL's).
    "float  dil_step(float e, float x)   { return 1.0 - (float)(x < e); }\n"
    "float2 dil_step(float2 e, float2 x) { return 1.0 - (float2)(x < e); }\n"
    "float3 dil_step(float3 e, float3 x) { return 1.0 - (float3)(x < e); }\n"
    "float4 dil_step(float4 e, float4 x) { return 1.0 - (float4)(x < e); }\n"
    // GLSL's sign() of a float is a float; HLSL's is an int.
    "float  dil_sign(float x)  { return (float)sign(x); }\n"
    "float2 dil_sign(float2 x) { return (float2)sign(x); }\n"
    "float3 dil_sign(float3 x) { return (float3)sign(x); }\n"
    "float4 dil_sign(float4 x) { return (float4)sign(x); }\n"
    // normalize() of a float, which HLSL's takes vectors for.
    "float  dil_normalize(float x) { return x / abs(x); }\n"
    // The inverse hyperbolic functions HLSL lacks.
    "float  dil_asinh(float x)  { return log(x + sqrt(x * x + 1.0)); }\n"
    "float2 dil_asinh(float2 x) { return log(x + sqrt(x * x + 1.0)); }\n"
    "float3 dil_asinh(float3 x) { return log(x + sqrt(x * x + 1.0)); }\n"
    "float4 dil_asinh(float4 x) { return log(x + sqrt(x * x + 1.0)); }\n"
    "float  dil_acosh(float x)  { return log(x + sqrt(x * x - 1.0)); }\n"
    "float2 dil_acosh(float2 x) { return log(x + sqrt(x * x - 1.0)); }\n"
    "float3 dil_acosh(float3 x) { return log(x + sqrt(x * x - 1.0)); }\n"
    "float4 dil_acosh(float4 x) { return log(x + sqrt(x * x - 1.0)); }\n"
    "float  dil_atanh(float x)  { return 0.5 * log((1.0 + x) / (1.0 - x)); }\n"
    "float2 dil_atanh(float2 x) { return 0.5 * log((1.0 + x) / (1.0 - x)); }\n"
    "float3 dil_atanh(float3 x) { return 0.5 * log((1.0 + x) / (1.0 - x)); }\n"
    "float4 dil_atanh(float4 x) { return 0.5 * log((1.0 + x) / (1.0 - x)); }\n";

std::string hlsl_program(const std::string& body)
{
    static const char* const kPrelude =
        // The registers dil/render/dil_d3d11.hlsl declares; the backend binds the
        // same constant buffer, texture and sampler for every pixel shader.
        "cbuffer Frame : register(b0)\n"
        "{\n"
        "    float4 uProj;\n"
        "    float4 uFlags;\n"
        "    float4 uEffect;\n"
        "    float4 uColor;\n"
        "    float4 uOffset;\n"
        "    float4 uU[4];\n"
        "};\n"
        "Texture2D    uTex : register(t0);\n"
        "SamplerState uSamp : register(s0);\n"
        // A ShaderEffect's own samplers.
        // dil_Opacity: the effect pass draws at full strength (dil_d3d11.cpp).
        "#define dil_Opacity (1.0)\n"
        "Texture2D    uTex1 : register(t1);\n"
        "Texture2D    uTex2 : register(t2);\n"
        "Texture2D    uTex3 : register(t3);\n"
        "float4 dil_tex1(float2 uv) { return uTex1.SampleLevel(uSamp, uv, 0); }\n"
        "float4 dil_tex2(float2 uv) { return uTex2.SampleLevel(uSamp, uv, 0); }\n"
        "float4 dil_tex3(float2 uv) { return uTex3.SampleLevel(uSamp, uv, 0); }\n"
        "struct VSOut { float4 pos : SV_Position; float2 uv : TEXCOORD0; float4 col : COLOR0; };\n"
        "static float2 dil_TexCoord0;\n"
        "static float4 fColor;\n"
        "#define u0 (uU[0].x)\n#define u1 (uU[0].y)\n#define u2 (uU[0].z)\n#define u3 (uU[0].w)\n"
        "#define u4 (uU[1].x)\n#define u5 (uU[1].y)\n#define u6 (uU[1].z)\n#define u7 (uU[1].w)\n"
        // SampleLevel's explicit LOD 0 is on purpose: an effect's source has no
        // mip chain, so this reads exactly what GL's implicit lookup reads (the
        // SPIR-V side's OpImageSampleExplicitLod Lod 0 matches). Kept out of the
        // emitted text so tools/linux/hlsl-identity.sh's goldens stand.
        "float4 dil_tex(float2 uv) { return uTex.SampleLevel(uSamp, uv, 0); }\n"
        "float  dil_mod(float x, float y)   { return x - y * floor(x / y); }\n"
        "float2 dil_mod(float2 x, float y)  { return x - y * floor(x / y); }\n"
        "float3 dil_mod(float3 x, float y)  { return x - y * floor(x / y); }\n"
        "float4 dil_mod(float4 x, float y)  { return x - y * floor(x / y); }\n"
        "float2 dil_mod(float2 x, float2 y) { return x - y * floor(x / y); }\n"
        "float3 dil_mod(float3 x, float3 y) { return x - y * floor(x / y); }\n"
        "float4 dil_mod(float4 x, float4 y) { return x - y * floor(x / y); }\n";
    return std::string(kPrelude) + kHelpers + "// ---- the shader ----\n" + body +
           "\n// ---- entry ----\n"
           "float4 ps_custom(VSOut i) : SV_Target\n"
           "{\n"
           "    dil_TexCoord0 = i.uv;\n"
           "    fColor = float4(0.0, 0.0, 0.0, 0.0);\n"
           "    dil_shader_main();\n"
           "    return fColor;\n"
           "}\n";
}

std::string hlsl_vertex_program(const std::string& body)
{
    static const char* const kPrelude =
        "cbuffer Frame : register(b0)\n"
        "{\n"
        "    float4 uProj;\n"
        "    float4 uFlags;\n"
        "    float4 uEffect;\n"
        "    float4 uColor;\n"
        "    float4 uOffset;\n"
        "    float4 uU[4];\n"
        "};\n"
        // GL's column-major dil_Matrix, which mul(dil_Matrix, v) reads as M * v.
        "cbuffer EffectVS : register(b1)\n"
        "{\n"
        "    float4x4 dil_Matrix;\n"
        "};\n"
        "#define dil_Opacity (1.0)\n"
        "struct VSIn  { float2 pos : POSITION; float2 uv : TEXCOORD0; float4 col : COLOR0; };\n"
        "struct VSOut { float4 pos : SV_Position; float2 uv : TEXCOORD0; float4 col : COLOR0; };\n"
        "static float4 dil_Vertex;\n"
        "static float2 dil_MultiTexCoord0;\n"
        "static float2 dil_TexCoord0;\n"
        "static float4 gl_Position;\n"
        "#define u0 (uU[0].x)\n#define u1 (uU[0].y)\n#define u2 (uU[0].z)\n#define u3 (uU[0].w)\n"
        "#define u4 (uU[1].x)\n#define u5 (uU[1].y)\n#define u6 (uU[1].z)\n#define u7 (uU[1].w)\n"
        "float  dil_mod(float x, float y)   { return x - y * floor(x / y); }\n"
        "float2 dil_mod(float2 x, float y)  { return x - y * floor(x / y); }\n"
        "float3 dil_mod(float3 x, float y)  { return x - y * floor(x / y); }\n"
        "float4 dil_mod(float4 x, float y)  { return x - y * floor(x / y); }\n"
        "float2 dil_mod(float2 x, float2 y) { return x - y * floor(x / y); }\n"
        "float3 dil_mod(float3 x, float3 y) { return x - y * floor(x / y); }\n"
        "float4 dil_mod(float4 x, float4 y) { return x - y * floor(x / y); }\n";
    return std::string(kPrelude) + kHelpers + "// ---- the shader ----\n" + body +
           "\n// ---- entry ----\n"
           "VSOut vs_custom(VSIn i)\n"
           "{\n"
           "    dil_Vertex         = float4(i.pos, 0.0, 1.0);\n"
           "    dil_MultiTexCoord0 = i.uv;\n"
           // Zero, as the SPIR-V and MSL wrappers preset it: a shader that
           // forgets to write dil_TexCoord0 must not pass UVs through on one
           // backend only (dilc review 2026-10-18).
           "    dil_TexCoord0      = float2(0.0, 0.0);\n"
           "    gl_Position       = float4(0.0, 0.0, 0.0, 1.0);\n"
           "    dil_shader_main();\n"
           "    VSOut o;\n"
           "    o.pos = gl_Position;\n"
           "    o.uv  = dil_TexCoord0;\n"
           "    o.col = i.col;\n"
           "    return o;\n"
           "}\n";
}

bool compile_hlsl(const std::string& fxc_path, const std::string& hlsl, std::string& bytecode, std::string& error,
                  const char* profile, const char* entry)
{
    namespace fs = std::filesystem;
    std::error_code ec;
    const fs::path  dir = fs::temp_directory_path(ec) / "dilc-hlsl";
    fs::create_directories(dir, ec);
    static int serial = 0;
    // Several dilc processes run at once (ninja), so a name is made of the
    // process too.
    const std::string stem = "fx" + std::to_string((long long)_getpid()) + "_" +
                             std::to_string((long long)std::chrono::steady_clock::now().time_since_epoch().count()) +
                             "_" + std::to_string(++serial);
    const fs::path src = dir / (stem + ".hlsl");
    const fs::path obj = dir / (stem + ".cso");
    const fs::path log = dir / (stem + ".log");
    {
        std::ofstream f(src, std::ios::binary);
        f << hlsl;
    }
    std::string cmd = "\"\"" + fxc_path + "\" /nologo /T " + profile + " /E " + entry + " /O3 /Fo \"" + obj.string() + "\" \"" +
                      src.string() + "\" > \"" + log.string() + "\" 2>&1\"";
    const int rc = std::system(cmd.c_str());
    if (rc != 0 || !fs::exists(obj))
    {
        std::ifstream l(log);
        std::stringstream ss;
        ss << l.rdbuf();
        error = ss.str();
        // fxc can also just die -- no message, no bytecode. Seen on a loop
        // whose result nothing uses, inside nested if / else with compound
        // conditions (review 2026-11-12e); the reader got an empty refusal.
        if (error.find_first_not_of(" \t\r\n") == std::string::npos)
            error = "fxc ended without a message (exit code " + std::to_string(rc) +
                    "): the compiler itself failed on this shader. Code whose result is never used -- "
                    "a loop that only fills a variable nothing reads -- is one known cause; take it out.\n";
        fs::remove(src, ec);
        fs::remove(log, ec);
        return false;
    }
    std::ifstream f(obj, std::ios::binary);
    std::stringstream ss;
    ss << f.rdbuf();
    bytecode = ss.str();
    fs::remove(src, ec);
    fs::remove(obj, ec);
    fs::remove(log, ec);
    return !bytecode.empty();
}

} // namespace dilc
