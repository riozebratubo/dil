#include "dil_glsl_subset.h"

#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <functional>
#include <map>
#include <set>

namespace dilc {
namespace glsl {

//-----------------------------------------------------------------------------
// Tokens
//-----------------------------------------------------------------------------

std::vector<Tk> tokenize(const std::string& s)
{
    std::vector<Tk> out;
    int             line = 1;
    size_t          i    = 0;
    const size_t    n    = s.size();
    // A line ends at LF, CRLF or a lone CR, as the .dil around the shader does
    // (dil_lexer.cpp). Only LF did: a preprocessor line of a CRLF file kept its
    // CR, which the message about it then quoted, and in a file of lone CRs a
    // `//` comment ran to the end of the shader (review 2026-11-14d).
    auto line_end = [&](size_t q) {
        return s[q] == '\n' || (s[q] == '\r' && (q + 1 >= n || s[q + 1] != '\n'));
    };
    auto end_of_line = [&](size_t from) {
        size_t j = from;
        while (j < n && s[j] != '\n' && s[j] != '\r')
            ++j;
        return j;
    };
    auto push = [&](T k, size_t from, size_t to) {
        out.push_back({ k, s.substr(from, to - from), line, from });
        for (size_t q = from; q < to; ++q)
            if (line_end(q))
                ++line;
    };
    bool line_start = true;
    while (i < n)
    {
        const char c = s[i];
        if (c == '\n' || c == ' ' || c == '\t' || c == '\r')
        {
            // Whether the run holds a line's end, looked for in the run alone:
            // find_first_of() from here read on to the end of the line for
            // every run of spaces, the square of a long line's length (40 s for
            // 100 000 operators in a row; review 2026-11-16).
            size_t j  = i;
            bool   nl = false;
            while (j < n && (s[j] == '\n' || s[j] == ' ' || s[j] == '\t' || s[j] == '\r'))
            {
                nl = nl || s[j] == '\n' || s[j] == '\r';
                ++j;
            }
            push(T::Space, i, j);
            if (nl)
                line_start = true;
            i = j;
            continue;
        }
        if (c == '/' && i + 1 < n && s[i + 1] == '/')
        {
            const size_t j = end_of_line(i);
            push(T::Comment, i, j);
            i = j;
            continue;
        }
        if (c == '/' && i + 1 < n && s[i + 1] == '*')
        {
            size_t j = s.find("*/", i + 2);
            j        = j == std::string::npos ? n : j + 2;
            push(T::Comment, i, j);
            i = j;
            continue;
        }
        if (c == '#' && line_start)
        {
            const size_t j = end_of_line(i);
            push(T::Preproc, i, j);
            i = j;
            continue;
        }
        line_start = false;
        if (isalpha((unsigned char)c) || c == '_')
        {
            size_t j = i;
            while (j < n && (isalnum((unsigned char)s[j]) || s[j] == '_'))
                ++j;
            push(T::Ident, i, j);
            i = j;
            continue;
        }
        if (isdigit((unsigned char)c) || (c == '.' && i + 1 < n && isdigit((unsigned char)s[i + 1])))
        {
            size_t j = i;
            while (j < n && (isalnum((unsigned char)s[j]) || s[j] == '.' ||
                             ((s[j] == '+' || s[j] == '-') && j > i && (s[j - 1] == 'e' || s[j - 1] == 'E') &&
                              s.compare(i, 2, "0x") != 0)))
                ++j;
            push(T::Number, i, j);
            i = j;
            continue;
        }
        push(T::Punct, i, i + 1);
        ++i;
    }
    return out;
}

//-----------------------------------------------------------------------------
// What is outside the subset
//-----------------------------------------------------------------------------

namespace {

struct Unsupported
{
    const char* word;
    const char* why;
};

const Unsupported kUnsupported[] = {
    { "mat2", "matrix types are not translated" },   { "mat3", "matrix types are not translated" },   { "mat4", "matrix types are not translated" },
    { "mat2x2", "matrix types are not translated" }, { "mat3x3", "matrix types are not translated" }, { "mat4x4", "matrix types are not translated" },
    { "mat2x3", "matrix types are not translated" }, { "mat3x2", "matrix types are not translated" }, { "mat2x4", "matrix types are not translated" },
    { "mat4x2", "matrix types are not translated" }, { "mat3x4", "matrix types are not translated" }, { "mat4x3", "matrix types are not translated" },
    { "sampler2D", "only `source` can be sampled" }, { "sampler3D", "only `source` can be sampled" },
    { "samplerCube", "only `source` can be sampled" },
    { "uniform", "declare nothing of your own; the eight numbers are u0 to u7" },
    { "varying", "there are no varyings" }, { "attribute", "there are no attributes" },
    { "layout", "there are no layout qualifiers" }, { "gl_FragCoord", "the fragment position is not available; use dil_TexCoord0" },
    { "gl_PointCoord", "there are no points" }, { "gl_FragDepth", "depth is not written" },
    { "textureSize", "only texture(source, coordinate) is translated" }, { "texelFetch", "only texture(source, coordinate) is translated" }, { "textureLod", "only texture(source, coordinate) is translated" },
    { "textureGrad", "only texture(source, coordinate) is translated" }, { "textureOffset", "only texture(source, coordinate) is translated" },
    { "lessThan", "the vector comparison functions are not translated" }, { "greaterThan", "the vector comparison functions are not translated" },
    { "lessThanEqual", "the vector comparison functions are not translated" }, { "greaterThanEqual", "the vector comparison functions are not translated" },
    { "equal", "the vector comparison functions are not translated" }, { "notEqual", "the vector comparison functions are not translated" },
    { "any", "any() and all() are not translated" }, { "all", "any() and all() are not translated" },
    { "struct", "declare no types of your own" },
    { "switch", "write an if/else chain" }, { "case", "write an if/else chain" }, { "default", "write an if/else chain" },
};

// What DIL's own shaders may say that a ShaderEffect may not.
bool builtin_allows(const std::string& w)
{
    static const std::set<std::string> s = { "mat4", "sampler2D", "uniform", "layout" };
    return s.count(w) != 0;
}

std::string fail_at(int line, const std::string& what)
{
    return "line " + std::to_string(line) + ": " + what;
}

} // namespace

bool check_subset(const std::vector<Tk>& tk, const Options& opt, std::string& error)
{
    const size_t n = tk.size();
    auto next_real = [&](size_t from) -> size_t {
        while (from < n && (tk[from].kind == T::Space || tk[from].kind == T::Comment))
            ++from;
        return from;
    };

    for (size_t i = 0; i < n; ++i)
    {
        const Tk& t = tk[i];
        if (t.kind == T::Space || t.kind == T::Comment || t.kind == T::Number)
            continue;
        if (t.kind == T::Punct)
        {
            // `^^` is valid GLSL, but HLSL has no logical exclusive or, and one
            // subset for every backend leaves it out.
            if (t.text == "^" && i + 1 < n && tk[i + 1].kind == T::Punct && tk[i + 1].text == "^")
            {
                error = fail_at(t.line, "`^^` is outside the ShaderEffect subset: HLSL has no "
                                        "logical exclusive or; write `(a) != (b)`");
                return false;
            }
            continue;
        }
        if (t.kind == T::Preproc)
        {
            // The version and extension lines belong to GLSL only and are
            // dropped; everything else -- #define and friends -- is refused,
            // since dilc compiles the shader for every backend itself and
            // carries no preprocessor.
            if (t.text.compare(0, 8, "#version") == 0 || t.text.compare(0, 10, "#extension") == 0)
                continue;
            error = fail_at(t.line, "the preprocessor line `" + t.text + "` is outside the "
                                    "ShaderEffect subset: nothing preprocesses the shader; write "
                                    "the value out");
            return false;
        }

        const std::string& w = t.text;
        if (w == "lowp" || w == "mediump" || w == "highp")
            continue;
        if (w == "precision")
        {
            // `precision mediump float;` -- the whole statement goes.
            while (i < n && !(tk[i].kind == T::Punct && tk[i].text == ";"))
                ++i;
            continue;
        }

        for (const Unsupported& u : kUnsupported)
            if (w == u.word && u.why[0] && !(opt.builtin && builtin_allows(w)))
            {
                error = fail_at(t.line, "`" + w + "` is outside the ShaderEffect subset: " + u.why +
                                            "; see \"Layers and effects\" in dil/README.md");
                return false;
            }
        if (w == "gl_FragColor")
        {
            // GLSL ES 1.00's output; the 3.00 a ShaderEffect is written in (and
            // Android compiles) has none, so it is not translated either.
            error = fail_at(t.line, "`gl_FragColor` is GLSL ES 1.00's; a ShaderEffect writes its "
                                    "colour to `fColor`");
            return false;
        }
        if (w.compare(0, 3, "gl_") == 0 && !((opt.builtin || opt.vertex) && w == "gl_Position"))
        {
            error = fail_at(t.line, "`" + w + "` is outside the ShaderEffect subset");
            return false;
        }

        // texture(source, uv) / texture2D(source, uv)
        if (w == "texture" || w == "texture2D")
        {
            // A ShaderEffect's vertex stage has nothing to sample: its
            // predeclarations have no `source`, and the fragment-centric
            // message ("may only sample `source`") only misled (dilc review
            // pass 2, 2026-10-18).
            if (opt.vertex && !opt.builtin)
            {
                error = fail_at(t.line, "a ShaderEffect's vertex stage samples nothing; texture() "
                                        "belongs in the fragment stage");
                return false;
            }
            const size_t open  = next_real(i + 1);
            const size_t arg   = open < n ? next_real(open + 1) : n;
            const size_t comma = arg < n ? next_real(arg + 1) : n;
            bool name_ok = arg < n && (opt.builtin ? tk[arg].kind == T::Ident : tk[arg].text == "source");
            if (!name_ok && arg < n && opt.iface)
                for (const EffectSampler& s : opt.iface->samplers)
                    name_ok = name_ok || tk[arg].text == s.name;
            if (open >= n || tk[open].text != "(" || !name_ok || comma >= n || tk[comma].text != ",")
            {
                error = fail_at(t.line, "texture() may only sample `source` or a `uniform sampler2D` the shader "
                                        "declares, as texture(source, coordinate)");
                return false;
            }
            i = comma;   // skips `( source ,`
            continue;
        }
    }
    return true;
}

//-----------------------------------------------------------------------------
// Types
//-----------------------------------------------------------------------------

std::string Type::name() const
{
    if (mat4)
        return "mat4";
    const char* pre = "";
    const char* sc  = "void";
    switch (base)
    {
    case Base::Void:    return "void";
    case Base::Sampler: return "sampler2D";
    case Base::Bool:    pre = "b"; sc = "bool"; break;
    case Base::Int:     pre = "i"; sc = "int"; break;
    case Base::UInt:    pre = "u"; sc = "uint"; break;
    case Base::Float:   pre = "";  sc = "float"; break;
    }
    if (n == 1)
        return sc;
    return std::string(pre) + "vec" + std::to_string(n);
}

//-----------------------------------------------------------------------------
// The parser and type checker
//-----------------------------------------------------------------------------

namespace {

struct Fail
{
    std::string msg;
};

[[noreturn]] void fail(int line, const std::string& what)
{
    throw Fail{ fail_at(line, what) };
}

struct Tok
{
    enum K { Ident, Number, Punct, End } kind = End;
    std::string text;
    int         line = 0;
    size_t      pos  = 0;   // byte range in the source text, [pos, end)
    size_t      end  = 0;
};

bool is_type_name(const std::string& w, Type& out, bool builtin)
{
    static const std::map<std::string, Type> m = {
        { "void",  { Base::Void, 1, false } },
        { "float", { Base::Float, 1, false } }, { "int", { Base::Int, 1, false } },
        { "uint",  { Base::UInt, 1, false } },  { "bool", { Base::Bool, 1, false } },
        { "vec2",  { Base::Float, 2, false } }, { "vec3", { Base::Float, 3, false } }, { "vec4", { Base::Float, 4, false } },
        { "ivec2", { Base::Int, 2, false } },   { "ivec3", { Base::Int, 3, false } },  { "ivec4", { Base::Int, 4, false } },
        { "uvec2", { Base::UInt, 2, false } },  { "uvec3", { Base::UInt, 3, false } }, { "uvec4", { Base::UInt, 4, false } },
        { "bvec2", { Base::Bool, 2, false } },  { "bvec3", { Base::Bool, 3, false } }, { "bvec4", { Base::Bool, 4, false } },
    };
    auto it = m.find(w);
    if (it != m.end())
    {
        out = it->second;
        return true;
    }
    if (builtin && w == "mat4")
    {
        out = { Base::Float, 4, true };
        return true;
    }
    if (builtin && w == "sampler2D")
    {
        out = { Base::Sampler, 1, false };
        return true;
    }
    return false;
}

Base common_base(Base a, Base b, int line, const std::string& what)
{
    auto num = [](Base x) { return x == Base::Int || x == Base::UInt || x == Base::Float; };
    if (a == Base::Bool && b == Base::Bool)
        return Base::Bool;
    if (!num(a) || !num(b))
        fail(line, what);
    if (a == Base::Float || b == Base::Float)
        return Base::Float;
    if (a == Base::UInt || b == Base::UInt)
        return Base::UInt;
    return Base::Int;
}

struct Parser
{
    const Options&         opt;
    bool                   vertex;
    std::vector<Tok>       t;
    size_t                 p = 0;
    Shader&                sh;
    std::vector<std::map<std::string, Var*>> scopes;
    std::vector<Func*>     callable;
    Func*                  cur = nullptr;
    int                    loop_depth = 0;   // how many loops are open around the statement being parsed
    // How deep the parser is in what nests (a bracket in a bracket, a block in
    // a block, `a = b = c`, `c ? a : d ? b : ...`, `else if`) and the most it
    // goes: the .dil around the shader has its limits (dil_parser.h) and the
    // shader had none, so 400 000 brackets ran dilc off its stack with no
    // word, and what dilc did take a driver's compiler would not (review
    // 2026-11-16). A pair of brackets is two of these levels.
    int                    nest = 0;
    static constexpr int   kMaxNest  = 1000;
    static constexpr int   kMaxChain = 5000;   // a + b + c + ..., a, b, c, ..., v.xyzw.xyzw...
    struct Nest
    {
        Parser& ps;
        Nest(Parser& parser, int line) : ps(parser)
        {
            if (++ps.nest > kMaxNest)
                fail(line, "the shader nests deeper than dilc and the compilers after it take; "
                           "split the expression or the block into functions");
        }
        ~Nest() { --ps.nest; }
    };
    static void chain_check(int n, int line)
    {
        if (n > kMaxChain)
            fail(line, "one expression strings more than " + std::to_string(kMaxChain) +
                       " operators together; split it");
    }
    // The loops open around the statement being parsed, innermost last: null
    // for a `for` / `while`, a do-while's own record otherwise.
    struct DoLoop
    {
        bool leaves = false;   // a `break` of its own, or a `return` somewhere inside
    };
    std::vector<DoLoop*>     loops;
    std::vector<DoLoopRange> do_loops;   // the do-whiles the HLSL rewrite must write as a `for`
    int                    next_in = 0, next_out = 0, next_sampler = 0, next_uniform = 0;
    std::vector<VecCompare> vec_cmps;   // every whole-vector == / != (for dil_hlsl.cpp)
    std::vector<TokenFact>  facts;      // what dil_hlsl.cpp needs to know about a token
    std::vector<TokenWrap>  wraps;      // and what it writes around a range
    std::vector<std::pair<size_t, size_t>> arg_ranges;   // parse_args(): each argument's byte range

    Parser(const Options& o, bool v, Shader& s) : opt(o), vertex(v), sh(s) {}

    //-- tokens --------------------------------------------------------------

    void lex(const std::vector<Tk>& raw)
    {
        static const char* const ops3[] = { "<<=", ">>=" };
        static const char* const ops2[] = { "&&", "||", "==", "!=", "<=", ">=", "<<", ">>", "++", "--",
                                            "+=", "-=", "*=", "/=", "%=", "&=", "|=", "^=" };
        for (size_t i = 0; i < raw.size(); ++i)
        {
            const Tk& r = raw[i];
            if (r.kind == T::Space || r.kind == T::Comment)
                continue;
            if (r.kind == T::Preproc)
            {
                // check_subset() has already refused anything else; a backstop
                // for a caller that skipped it.
                if (r.text.compare(0, 8, "#version") == 0 || r.text.compare(0, 10, "#extension") == 0)
                    continue;
                fail(r.line, "the preprocessor line `" + r.text + "` is outside the ShaderEffect "
                             "subset: nothing preprocesses the shader; write the value out");
            }
            Tok k;
            k.line = r.line;
            k.pos  = r.pos;
            k.end  = r.pos + r.text.size();
            if (r.kind == T::Ident)
            {
                k.kind = Tok::Ident;
                k.text = r.text;
            }
            else if (r.kind == T::Number)
            {
                k.kind = Tok::Number;
                k.text = r.text;
            }
            else
            {
                k.kind = Tok::Punct;
                k.text = r.text;
                // Glue an operator the tokenizer saw as separate characters.
                auto adj = [&](size_t j) { return j < raw.size() && raw[j].kind == T::Punct; };
                if (adj(i + 1) && adj(i + 2))
                {
                    const std::string s3 = r.text + raw[i + 1].text + raw[i + 2].text;
                    for (const char* o : ops3)
                        if (s3 == o)
                        {
                            k.text = s3;
                            k.end  = raw[i + 2].pos + raw[i + 2].text.size();
                            i += 2;
                            break;
                        }
                }
                if (k.text.size() == 1 && adj(i + 1))
                {
                    const std::string s2 = r.text + raw[i + 1].text;
                    for (const char* o : ops2)
                        if (s2 == o)
                        {
                            k.text = s2;
                            k.end  = raw[i + 1].pos + raw[i + 1].text.size();
                            i += 1;
                            break;
                        }
                }
            }
            t.push_back(k);
        }
        Tok e;
        e.kind = Tok::End;
        e.line = raw.empty() ? 1 : raw.back().line;
        e.pos = e.end = raw.empty() ? 0 : raw.back().pos + raw.back().text.size();
        t.push_back(e);
    }

    const Tok& peek(size_t k = 0) const { return t[p + k < t.size() ? p + k : t.size() - 1]; }
    bool       eof() const { return t[p].kind == Tok::End; }
    bool       is(const char* s, size_t k = 0) const
    {
        const Tok& x = peek(k);
        return x.kind != Tok::End && x.kind != Tok::Number && x.text == s;
    }
    bool accept(const char* s)
    {
        if (is(s))
        {
            ++p;
            return true;
        }
        return false;
    }
    void expect(const char* s)
    {
        if (!accept(s))
            fail(peek().line, std::string("expected `") + s + "`, found `" + (eof() ? "end of the shader" : peek().text) + "`");
    }
    std::string expect_ident(const char* what)
    {
        if (peek().kind != Tok::Ident)
            fail(peek().line, std::string("expected ") + what + ", found `" + (eof() ? "end of the shader" : peek().text) + "`");
        return t[p++].text;
    }
    void skip_precision()
    {
        while (is("lowp") || is("mediump") || is("highp"))
            ++p;
    }

    //-- scopes --------------------------------------------------------------

    Var* new_var(const std::string& name, Type ty, Storage st, int line)
    {
        sh.vars.emplace_back();
        Var* v   = &sh.vars.back();
        v->name  = name;
        v->type  = ty;
        v->storage = st;
        v->line  = line;
        return v;
    }

    Var* lookup(const std::string& name)
    {
        for (size_t i = scopes.size(); i-- > 0;)
        {
            auto it = scopes[i].find(name);
            if (it != scopes[i].end())
                return it->second;
        }
        return nullptr;
    }

    void declare(Var* v)
    {
        // The predeclared interface sits in the outermost scope. A shader's own
        // `vec4 fColor;` would not collide there -- it would shadow, the writes
        // would land on the copy, and the real output would stay black -- so
        // redeclaring one of its names is refused outright, at any scope.
        if (!scopes.empty() && scopes.front().count(v->name))
            fail(v->line, opt.builtin
                              ? "`" + v->name + "` is predeclared and cannot be redeclared"
                              : "`" + v->name + "` is part of the ShaderEffect's interface "
                                "(dil_TexCoord0, fColor, source, dil_Opacity, u0..u7) and cannot be "
                                "redeclared; pick another name");
        check_name(v->name, v->line);
        // A global may not share its name with a function: GLSL keeps one
        // namespace at global scope (dilc review 2026-10-19).
        if (scopes.size() == 2)
            for (const auto& f : sh.funcs)
                if (f->name == v->name)
                    fail(v->line, "`" + v->name + "` is already a function; a global variable cannot "
                                  "take its name");
        auto& top = scopes.back();
        if (top.count(v->name) && scopes.size() > 1)
            fail(v->line, "`" + v->name + "` is already declared in this scope");
        top[v->name] = v;
    }

    // What no name of the shader's own may be: a word GLSL keeps for its own
    // syntax, one it reserves, or dilc's dil_ prefix. For variables (declare),
    // functions (parse_function) and a ShaderEffect's own uniforms and
    // samplers (predeclare).
    void check_name(const std::string& name, int line)
    {
        // GLSL's keywords and type names: `float if = u0;` or `float vec2;`
        // reached GL and fxc as a syntax error (dilc review 2026-10-19).
        static const std::set<std::string> kGlslKeywords = {
            "if", "else", "for", "while", "do", "break", "continue", "return", "discard", "switch",
            "case", "default", "struct", "true", "false", "void", "bool", "int", "uint", "float",
            "vec2", "vec3", "vec4", "ivec2", "ivec3", "ivec4", "uvec2", "uvec3", "uvec4",
            "bvec2", "bvec3", "bvec4", "mat2", "mat3", "mat4", "mat2x2", "mat2x3", "mat2x4",
            "mat3x2", "mat3x3", "mat3x4", "mat4x2", "mat4x3", "mat4x4", "sampler2D", "sampler3D",
            "samplerCube", "sampler2DShadow", "samplerCubeShadow", "sampler2DArray",
            "sampler2DArrayShadow", "isampler2D", "isampler3D", "isamplerCube", "isampler2DArray",
            "usampler2D", "usampler3D", "usamplerCube", "usampler2DArray",
        };
        if (kGlslKeywords.count(name))
            fail(line, "`" + name + "` is a GLSL keyword and cannot name anything; pick another name");
        // A name GLSL itself reserves. The Android backend compiles the
        // ORIGINAL text with the system's GL compiler, where `float in;` or
        // `float half;` fails at app start although SPIR-V, HLSL and MSL all
        // rename or do not care (dilc review 2026-10-18).
        static const std::set<std::string> kGlslReserved = {
            "in", "out", "inout", "attribute", "varying", "uniform", "const", "layout",
            "centroid", "flat", "smooth", "noperspective", "patch", "sample", "invariant",
            "precise", "precision", "lowp", "mediump", "highp", "coherent", "volatile",
            "restrict", "readonly", "writeonly", "shared", "subroutine",
            "asm", "class", "union", "enum", "typedef", "template", "this", "resource",
            "goto", "inline", "noinline", "public", "static", "extern", "external",
            "interface", "long", "short", "double", "half", "fixed", "unsigned",
            "superp", "input", "output", "filter", "sizeof", "cast", "namespace",
            "using", "common", "partition", "active",
        };
        if (kGlslReserved.count(name))
            fail(line, "`" + name + "` is a word GLSL reserves, and the GL backend "
                       "compiles this shader as written; pick another name");
        // dilc's own namespace: the HLSL prelude defines dil_mod, dil_tex and
        // dil_shader_main, and the MSL emitter writes dil_ helpers of its own.
        // One shared refusal instead of a per-backend rename (dilc review
        // pass 2, 2026-10-18).
        if (!opt.builtin && !opt.own_names && name.compare(0, 4, "dil_") == 0)
            fail(line, "`" + name + "` starts with `dil_`, which dilc reserves for the "
                       "helpers it writes around the shader; pick another name");
    }

    //-- expression building helpers ----------------------------------------

    ExprP node(Ek k, Type ty, int line)
    {
        ExprP e(new Expr);
        e->kind = k;
        e->type = ty;
        e->line = line;
        return e;
    }

    // `e` as a value of base `b`, same size.
    ExprP convert_base(ExprP e, Base b)
    {
        if (e->type.base == b)
            return e;
        ExprP c = node(Ek::Convert, e->type.with_base(b), e->line);
        c->args.push_back(std::move(e));
        return c;
    }

    ExprP splat(ExprP e, int n)
    {
        if (n == 1 || e->type.n != 1)
            return e;
        ExprP s = node(Ek::Splat, e->type.with_n(n), e->line);
        s->args.push_back(std::move(e));
        return s;
    }

    bool implicit_ok(Base from, Base to)
    {
        if (from == to)
            return true;
        if (to == Base::Float)
            return from == Base::Int || from == Base::UInt;
        if (to == Base::UInt)
            return from == Base::Int;
        return false;
    }

    // `e` where a value of type `want` is needed (an initialiser, an argument,
    // a return value).
    ExprP coerce(ExprP e, const Type& want, int line, const char* what)
    {
        if (e->type == want)
            return e;
        if (e->type.mat4 || want.mat4 || e->type.n != want.n || !implicit_ok(e->type.base, want.base) ||
            e->type.base == Base::Void || e->type.base == Base::Sampler)
            fail(line, std::string("cannot use a ") + e->type.name() + " as " + what + ": a " + want.name() + " is needed");
        return convert_base(std::move(e), want.base);
    }

    static bool is_lvalue(const Expr& e)
    {
        if (e.kind == Ek::Var)
            return !e.var->is_const && (e.var->storage == Storage::Local || e.var->storage == Storage::Global ||
                                        e.var->storage == Storage::Output ||
                                        (e.var->storage == Storage::Param));
        if (e.kind == Ek::Swizzle)
        {
            // No component twice.
            for (size_t i = 0; i < e.comps.size(); ++i)
                for (size_t j = i + 1; j < e.comps.size(); ++j)
                    if (e.comps[i] == e.comps[j])
                        return false;
            return is_lvalue(*e.args[0]);
        }
        return false;
    }

    //-- expressions ---------------------------------------------------------

    ExprP parse_expr()
    {
        ExprP e = parse_assign();
        for (int chain = 0; is(","); ++chain)
        {
            const int line = peek().line;
            chain_check(chain, line);
            ++p;
            ExprP r = parse_assign();
            ExprP c = node(Ek::Comma, r->type, line);
            c->args.push_back(std::move(e));
            c->args.push_back(std::move(r));
            e = std::move(c);
        }
        return e;
    }

    static bool assign_op(const std::string& s)
    {
        return s == "=" || s == "+=" || s == "-=" || s == "*=" || s == "/=" || s == "%=" || s == "&=" || s == "|=" ||
               s == "^=" || s == "<<=" || s == ">>=";
    }

    // fxc's optimiser works out an unsigned `/` or `%` of a number past 2^31
    // with the dividend sign-extended to 64 bits. It does so wherever it
    // knows the value or its range: `(3272462994u - uint(k)) % 85147u` with k
    // from 0 to 50 came out 48151 on Direct3D and 8343 everywhere else, and
    // the same `/` as a constant that had nothing of the quotient. The HLSL
    // therefore calls dil_udiv / dil_umod, which divide half the number and
    // put the last bit back -- no dividend past 2^31 is left for fxc to
    // fold (review 2026-11-12e). The call's opening text for `op`.
    static std::string unsigned_division(const std::string& op) { return op == "/" ? "dil_udiv(" : "dil_umod("; }

    ExprP parse_assign()
    {
        const Nest   level(*this, peek().line);
        const size_t from = p;   // the first token of the left side
        ExprP lhs = parse_cond();
        if (peek().kind == Tok::Punct && assign_op(peek().text))
        {
            const int         line  = peek().line;
            const std::string op    = peek().text;
            const size_t      op_at = p;
            ++p;
            if (!is_lvalue(*lhs))
                fail(line, "the left side of `" + op + "` cannot be assigned to");
            ExprP rhs = parse_assign();
            ExprP a   = node(Ek::Assign, lhs->type, line);
            if (op == "=")
            {
                a->op = "=";
                rhs   = coerce(std::move(rhs), lhs->type, line, "the value of an assignment");
            }
            else
            {
                const std::string bop = op.substr(0, op.size() - 1);
                a->op                 = bop;
                rhs                   = compound_rhs(bop, lhs->type, std::move(rhs), line);
            }
            // `n /= d` on unsigneds is written `n = dil_udiv(n, d)`.
            if ((op == "/=" || op == "%=") && lhs->type.base == Base::UInt && p > op_at + 1)
            {
                TokenFact f;
                f.pos   = t[op_at].pos;
                f.kind  = TokenFact::UDivAssign;
                f.name  = unsigned_division(op.substr(0, 1));
                f.value = (long long)t[from].pos;
                facts.push_back(f);
                wraps.push_back({ t[op_at + 1].pos, t[p - 1].end, "", ")" });
            }
            a->args.push_back(std::move(lhs));
            a->args.push_back(std::move(rhs));
            return a;
        }
        return lhs;
    }

    // The right side of `x op= y`, converted as `x op y` would, and checked to
    // leave x's own type.
    ExprP compound_rhs(const std::string& bop, const Type& lt, ExprP rhs, int line)
    {
        const bool shift = bop == "<<" || bop == ">>";
        if (lt.mat4 || rhs->type.mat4)
            fail(line, "matrix arithmetic assignments are not supported");
        if (!lt.is_numeric())
            fail(line, "`" + bop + "=` needs numbers, not a " + lt.name());
        if (bop == "%" || shift || bop == "&" || bop == "|" || bop == "^")
        {
            if (lt.base == Base::Float || rhs->type.base == Base::Float)
                fail(line, "`" + bop + "=` is for integers");
        }
        if (rhs->type.n != 1 && rhs->type.n != lt.n)
            fail(line, "cannot apply `" + bop + "=` to a " + lt.name() + " and a " + rhs->type.name());
        if (shift)
        {
            rhs = splat(std::move(rhs), lt.n);
            return rhs;
        }
        if (!implicit_ok(rhs->type.base, lt.base))
            fail(line, "cannot apply `" + bop + "=` to a " + lt.name() + " and a " + rhs->type.name());
        rhs = convert_base(std::move(rhs), lt.base);
        rhs = splat(std::move(rhs), lt.n);
        return rhs;
    }

    // Whether `e` assigns, compound-assigns or in/decrements somewhere inside.
    // Behind `&&` / `||` and in the arms of `?:` such an operand is refused:
    // GLSL short-circuits, but Direct3D (fxc's SM4/SM5 output) evaluates both
    // sides, so the side effect would run on one backend and not the others
    // (dilc review pass 2, 2026-10-18).
    // (A call is judged after the parse, when every callee's body is known:
    // check_calls_behind_conditionals().)
    static bool has_side_effect(const Expr& e)
    {
        if (e.kind == Ek::Assign || e.kind == Ek::IncDec || (e.kind == Ek::Builtin && e.name == "modf"))
            return true;
        for (const ExprP& a : e.args)
            if (a && has_side_effect(*a))
                return true;
        return false;
    }

    ExprP parse_cond()
    {
        ExprP c = parse_binary(0);
        if (is("?"))
        {
            const int line = peek().line;
            ++p;
            ExprP a = parse_expr();
            expect(":");
            ExprP b = parse_assign();
            if (has_side_effect(*a) || has_side_effect(*b))
                fail(line, "an arm of `?:` assigns or increments: Direct3D evaluates both arms "
                           "of `?:` (and both sides of `&&` and `||`), so the side effect would "
                           "run even when the other arm is chosen; write an if/else statement");
            if (c->type != Type{ Base::Bool, 1, false })
                fail(line, "the condition of `?:` must be a bool, not a " + c->type.name());
            if (a->type != b->type)
            {
                // int/float mixes widen to the wider.
                if (a->type.n == b->type.n && !a->type.mat4 && a->type.is_numeric() && b->type.is_numeric())
                {
                    const Base cb = common_base(a->type.base, b->type.base, line, "bad `?:`");
                    a             = convert_base(std::move(a), cb);
                    b             = convert_base(std::move(b), cb);
                }
                else
                    fail(line, "the two sides of `?:` are a " + a->type.name() + " and a " + b->type.name());
            }
            ExprP e = node(Ek::Cond, a->type, line);
            e->args.push_back(std::move(c));
            e->args.push_back(std::move(a));
            e->args.push_back(std::move(b));
            return e;
        }
        return c;
    }

    static int prec(const std::string& s)
    {
        if (s == "||") return 1;
        if (s == "&&") return 3;
        if (s == "|") return 4;
        if (s == "^") return 5;
        if (s == "&") return 6;
        if (s == "==" || s == "!=") return 7;
        if (s == "<" || s == ">" || s == "<=" || s == ">=") return 8;
        if (s == "<<" || s == ">>") return 9;
        if (s == "+" || s == "-") return 10;
        if (s == "*" || s == "/" || s == "%") return 11;
        return -1;
    }

    ExprP parse_binary(int min_prec)
    {
        const size_t from = p;   // the first token of lhs
        ExprP lhs = parse_unary();
        for (int chain = 0;; ++chain)
        {
            if (peek().kind != Tok::Punct)
                break;
            chain_check(chain, peek().line);
            const std::string op = peek().text;
            const int         pr = prec(op);
            if (pr < 0 || pr < min_prec)
                break;
            const int    line  = peek().line;
            const size_t op_at = p;
            ++p;
            ExprP rhs = parse_binary(pr + 1);
            const size_t last = p - 1;   // the last token of rhs
            lhs       = make_binary(op, std::move(lhs), std::move(rhs), line);
            if (lhs->kind == Ek::Binary && (op == "+" || op == "-" || op == "*" || op == "<<") && op_at > from)
                keep_from_folding(*lhs, from, op_at - 1);
            if (lhs->kind == Ek::Binary && (op == "/" || op == "%") && lhs->type.base == Base::UInt)
            {
                wraps.push_back({ t[from].pos, t[last].end, unsigned_division(op), ")" });
                TokenFact f;
                f.pos  = t[op_at].pos;
                f.kind = TokenFact::UDivComma;
                facts.push_back(f);
            }
            // A whole-vector == / != folds to ONE bool in GLSL; dil_hlsl.cpp
            // wraps these source ranges in all() / any() (review pass 2).
            if (lhs->kind == Ek::Binary && (lhs->op == "==" || lhs->op == "!=") &&
                lhs->args[0]->type.is_vector())
                vec_cmps.push_back({ t[from].pos, t[last].end, lhs->op == "==" });
        }
        return lhs;
    }

    ExprP make_binary(const std::string& op, ExprP a, ExprP b, int line)
    {
        const std::string bad = "cannot apply `" + op + "` to a " + a->type.name() + " and a " + b->type.name();
        if (op == "&&" || op == "||")
        {
            const Type bt{ Base::Bool, 1, false };
            if (a->type != bt || b->type != bt)
                fail(line, bad);
            if (has_side_effect(*b))
                fail(line, "the right side of `" + op + "` assigns or increments: Direct3D "
                           "evaluates both sides of `&&`, `||` and `?:`, so the side effect "
                           "would run even when the left side already decides; write it as its "
                           "own statement");
            ExprP e = node(Ek::Logic, bt, line);
            e->op   = op;
            e->args.push_back(std::move(a));
            e->args.push_back(std::move(b));
            return e;
        }
        if (a->type.mat4 || b->type.mat4)
        {
            if (op == "*" && a->type.mat4 && b->type == Type{ Base::Float, 4, false })
            {
                ExprP e = node(Ek::Binary, b->type, line);
                e->op   = "*";
                e->args.push_back(std::move(a));
                e->args.push_back(std::move(b));
                return e;
            }
            fail(line, bad + "; only mat4 * vec4 is supported");
        }
        if (a->type.base == Base::Sampler || b->type.base == Base::Sampler || a->type.is_void() || b->type.is_void())
            fail(line, bad);

        const bool shift = op == "<<" || op == ">>";
        if (shift)
        {
            if (!(a->type.base == Base::Int || a->type.base == Base::UInt) ||
                !(b->type.base == Base::Int || b->type.base == Base::UInt) ||
                (b->type.n != 1 && b->type.n != a->type.n))
                fail(line, bad);
            const Type at = a->type;
            ExprP      e  = node(Ek::Binary, at, line);
            e->op         = op;
            e->args.push_back(std::move(a));
            e->args.push_back(splat(std::move(b), at.n));
            return e;
        }

        // Common type: the wider base, the larger size (a scalar spreads).
        const bool eq = op == "==" || op == "!=";
        if (a->type.base == Base::Bool || b->type.base == Base::Bool)
        {
            if (!eq || a->type != b->type)
                fail(line, bad);
        }
        else if (a->type.n != b->type.n && a->type.n != 1 && b->type.n != 1)
            fail(line, bad);
        const Base cb = (a->type.base == Base::Bool) ? Base::Bool : common_base(a->type.base, b->type.base, line, bad);
        const int  n  = a->type.n > b->type.n ? a->type.n : b->type.n;
        a             = splat(convert_base(std::move(a), cb), n);
        b             = splat(convert_base(std::move(b), cb), n);
        const Type ct = a->type;

        const bool cmp = op == "<" || op == ">" || op == "<=" || op == ">=";
        if (cmp)
        {
            if (!ct.is_scalar() || ct.base == Base::Bool)
                fail(line, bad + "; comparisons take one number each");
            ExprP e = node(Ek::Binary, Type{ Base::Bool, 1, false }, line);
            e->op   = op;
            e->args.push_back(std::move(a));
            e->args.push_back(std::move(b));
            return e;
        }
        if (eq)
        {
            ExprP e = node(Ek::Binary, Type{ Base::Bool, 1, false }, line);
            e->op   = op;
            e->args.push_back(std::move(a));
            e->args.push_back(std::move(b));
            return e;
        }
        if (op == "%" || op == "&" || op == "|" || op == "^")
        {
            if (ct.base != Base::Int && ct.base != Base::UInt)
                fail(line, bad + "; `" + op + "` is for integers");
        }
        else if (ct.base == Base::Bool)
            fail(line, bad);
        ExprP e = node(Ek::Binary, ct, line);
        e->op   = op;
        e->args.push_back(std::move(a));
        e->args.push_back(std::move(b));
        return e;
    }

    ExprP parse_unary()
    {
        const Nest level(*this, peek().line);
        const Tok& k = peek();
        if (k.kind == Tok::Punct)
        {
            const int line = k.line;
            if (k.text == "++" || k.text == "--")
            {
                const std::string op = k.text;
                ++p;
                ExprP x = parse_unary();
                return incdec(op, std::move(x), true, line);
            }
            if (k.text == "-" || k.text == "+" || k.text == "!" || k.text == "~")
            {
                const std::string op = k.text;
                ++p;
                const size_t first = p;   // the operand's first token
                ExprP x = parse_unary();
                if (x->type.mat4 || x->type.base == Base::Sampler || x->type.is_void())
                    fail(line, "cannot apply `" + op + "` to a " + x->type.name());
                if (op == "!" && x->type != Type{ Base::Bool, 1, false })
                    fail(line, "`!` needs a bool, not a " + x->type.name());
                if (op == "~" && x->type.base != Base::Int && x->type.base != Base::UInt)
                    fail(line, "`~` needs an integer, not a " + x->type.name());
                if ((op == "-" || op == "+") && !x->type.is_numeric())
                    fail(line, "`" + op + "` needs a number, not a " + x->type.name());
                if (op == "+")
                    return x;
                ExprP e = node(Ek::Unary, x->type, line);
                e->op   = op;
                e->args.push_back(std::move(x));
                if (op == "-" && p > first)
                    keep_from_folding(*e, first, p - 1);
                return e;
            }
        }
        return parse_postfix();
    }

    ExprP incdec(const std::string& op, ExprP x, bool prefix, int line)
    {
        if (!is_lvalue(*x) || !x->type.is_numeric())
            fail(line, "`" + op + "` needs a number variable");
        ExprP e   = node(Ek::IncDec, x->type, line);
        e->op     = op;
        e->prefix = prefix;
        e->args.push_back(std::move(x));
        return e;
    }

    ExprP parse_postfix()
    {
        ExprP e = parse_primary();
        for (int chain = 0;; ++chain)
        {
            const int line = peek().line;
            chain_check(chain, line);
            if (is("."))
            {
                ++p;
                const std::string m = expect_ident("a member name");
                e                   = make_swizzle(std::move(e), m, line);
            }
            else if (is("["))
            {
                ++p;
                ExprP idx = parse_expr();
                expect("]");
                if (!e->type.is_vector())
                    fail(line, "only vectors can be indexed; arrays and matrices are outside the ShaderEffect subset");
                if (idx->type.base != Base::Int && idx->type.base != Base::UInt)
                    fail(line, "an index must be an integer");
                if (idx->type.n != 1)
                    fail(line, "an index must be a single integer");
                // A constant index out of range is a compile-time error in
                // GLSL (and fxc's X3504): refused here, not at app start
                // (dilc review 2026-10-19).
                {
                    const Expr* lit = idx.get();
                    bool        neg = false;
                    while (lit->kind == Ek::Convert)
                        lit = lit->args[0].get();
                    if (lit->kind == Ek::Unary && lit->op == "-")
                    {
                        neg = true;
                        lit = lit->args[0].get();
                    }
                    if (lit->kind == Ek::Lit)
                    {
                        long long k = lit->type.base == Base::UInt ? (long long)(uint32_t)lit->i
                                                                   : (long long)(int32_t)lit->i;
                        if (neg)
                            k = -k;
                        if (k < 0 || k >= e->type.n)
                            fail(line, "index " + std::to_string(k) + " is out of range for a " +
                                           e->type.name() + " (0 to " + std::to_string(e->type.n - 1) + ")");
                    }
                }
                ExprP x = node(Ek::Index, e->type.with_n(1), line);
                x->args.push_back(std::move(e));
                x->args.push_back(std::move(idx));
                e = std::move(x);
            }
            else if (is("++") || is("--"))
            {
                const std::string op = peek().text;
                ++p;
                e = incdec(op, std::move(e), false, line);
            }
            else
                break;
        }
        return e;
    }

    ExprP make_swizzle(ExprP e, const std::string& m, int line)
    {
        if (!e->type.is_vector())
            fail(line, "`." + m + "` needs a vector, not a " + e->type.name());
        if (m.empty() || m.size() > 4)
            fail(line, "`." + m + "` is not a swizzle");
        const char* sets[] = { "xyzw", "rgba", "stpq" };
        const char* set    = nullptr;
        for (const char* s : sets)
            if (strchr(s, m[0]))
                set = s;
        if (!set)
            fail(line, "`." + m + "` is not a swizzle");
        std::vector<int> comps;
        for (char c : m)
        {
            const char* q = strchr(set, c);
            if (!q || c == 0 || (int)(q - set) >= e->type.n)
                fail(line, "`." + m + "` is not a swizzle of a " + e->type.name());
            comps.push_back((int)(q - set));
        }
        // A swizzle of a swizzle is one swizzle.
        if (e->kind == Ek::Swizzle)
        {
            std::vector<int> composed;
            for (int c : comps)
                composed.push_back(e->comps[(size_t)c]);
            ExprP inner = std::move(e->args[0]);
            ExprP s     = node(Ek::Swizzle, inner->type.with_n((int)composed.size()), line);
            s->comps    = composed;
            s->args.push_back(std::move(inner));
            return s;
        }
        ExprP s  = node(Ek::Swizzle, e->type.with_n((int)comps.size()), line);
        s->comps = comps;
        s->args.push_back(std::move(e));
        return s;
    }

    ExprP parse_number(const Tok& k)
    {
        std::string s = k.text;
        const int   line = k.line;
        const bool  hex = s.size() > 1 && s[0] == '0' && (s[1] == 'x' || s[1] == 'X');
        bool        is_float = false;
        if (!hex)
            is_float = s.find('.') != std::string::npos || s.find('e') != std::string::npos ||
                       s.find('E') != std::string::npos;
        if (is_float)
        {
            if (!s.empty() && (s.back() == 'f' || s.back() == 'F'))
                s.pop_back();
            char*        end = nullptr;
            const double v   = strtod(s.c_str(), &end);
            if (!end || *end)
                fail(line, "`" + k.text + "` is not a number");
            ExprP e = node(Ek::Lit, Type{ Base::Float, 1, false }, line);
            e->f    = v;
            return e;
        }
        bool uns = false;
        if (!s.empty() && (s.back() == 'u' || s.back() == 'U'))
        {
            uns = true;
            s.pop_back();
        }
        char*              end = nullptr;
        const unsigned long long v = strtoull(s.c_str(), &end, hex ? 16 : (s.size() > 1 && s[0] == '0' ? 8 : 10));
        if (!end || *end || s.empty())
            fail(line, "`" + k.text + "` is not a number");
        if (v > 0xFFFFFFFFull)
            fail(line, "`" + k.text + "` is too large for 32 bits");
        ExprP e = node(Ek::Lit, Type{ uns ? Base::UInt : Base::Int, 1, false }, line);
        e->i    = (long long)v;
        // `0xFFFFFFFF` is an int in GLSL: the bit pattern, -1. fxc reads it
        // as a uint (4294967295), so the HLSL rewrite writes the value out.
        if (!uns && v > 0x7FFFFFFFull)
        {
            TokenFact f;
            f.pos   = k.pos;
            f.kind  = TokenFact::IntLit;
            f.value = (long long)(int32_t)(uint32_t)v;
            facts.push_back(f);
        }
        return e;
    }

    ExprP parse_primary()
    {
        const Tok k = peek();
        if (k.kind == Tok::Number)
        {
            ++p;
            return parse_number(k);
        }
        if (k.kind == Tok::Punct && k.text == "(")
        {
            ++p;
            ExprP e = parse_expr();
            expect(")");
            return e;
        }
        if (k.kind != Tok::Ident)
            fail(k.line, std::string("expected an expression, found `") + (eof() ? "end of the shader" : k.text) + "`");
        ++p;
        const std::string& w = k.text;
        if (w == "true" || w == "false")
        {
            ExprP e = node(Ek::Lit, Type{ Base::Bool, 1, false }, k.line);
            e->i    = w == "true";
            return e;
        }
        if (is("("))
            return parse_call(w, k.line, k.pos);
        Type ty;
        if (is_type_name(w, ty, opt.builtin))
            fail(k.line, "`" + w + "` is a type; write " + w + "(...) to make one");
        Var* v = lookup(w);
        if (!v)
        {
            if (w == "source")
                fail(k.line, "`source` can only be sampled, as texture(source, coordinate)");
            fail(k.line, "`" + w + "` is not declared");
        }
        if (v->storage == Storage::Sampler)
            fail(k.line, "`" + w + "` can only be sampled, as texture(" + w + ", coordinate)");
        ExprP e = node(Ek::Var, v->type, k.line);
        e->var  = v;
        return e;
    }

    //-- calls ---------------------------------------------------------------

    std::vector<ExprP> parse_args()
    {
        std::vector<ExprP> a;
        expect("(");
        std::vector<std::pair<size_t, size_t>> ranges;
        if (!is(")"))
        {
            for (;;)
            {
                const size_t from = peek().pos;
                a.push_back(parse_assign());
                ranges.push_back({ from, t[p - 1].end });
                if (!accept(","))
                    break;
            }
        }
        expect(")");
        arg_ranges = std::move(ranges);
        return a;
    }

    ExprP parse_call(const std::string& w, int line, size_t pos)
    {
        Type ctor;
        if (is_type_name(w, ctor, opt.builtin))
        {
            if (ctor.is_void() || ctor.base == Base::Sampler)
                fail(line, "`" + w + "` cannot be constructed");
            std::vector<ExprP> a = parse_args();
            return make_ctor(ctor, std::move(a), line, arg_ranges);
        }
        // A variable hides a function of its name, built-in or the shader's
        // own, for as long as it is in scope: `vec2 step; step(a, b)` is an
        // error in GLSL (and on fxc and Metal) -- dilc review 2026-10-19.
        if (Var* hv = lookup(w); hv && w != "texture" && w != "texture2D")
            fail(line, "`" + w + "` is a variable here, not a function: a variable of the name hides "
                           "the function for as long as it is in scope; rename the variable");
        if (w == "texture" || w == "texture2D")
        {
            if (vertex && !opt.builtin)
                fail(line, "a ShaderEffect's vertex stage samples nothing; texture() belongs in "
                           "the fragment stage");
            expect("(");
            if (peek().kind != Tok::Ident)
                fail(line, "texture() may only sample `source`, as texture(source, coordinate)");
            const std::string sname = t[p++].text;
            Var*              sv    = lookup(sname);
            if (!sv || sv->storage != Storage::Sampler)
                fail(line, "texture() may only sample `source`, as texture(source, coordinate)");
            expect(",");
            ExprP uv = parse_assign();
            if (accept(","))
                fail(line, "texture() takes a sampler and a coordinate only");
            expect(")");
            uv = coerce(std::move(uv), Type{ Base::Float, 2, false }, line, "a texture coordinate");
            ExprP e = node(Ek::Texture, Type{ Base::Float, 4, false }, line);
            e->var  = sv;
            e->args.push_back(std::move(uv));
            return e;
        }
        std::vector<ExprP> a = parse_args();

        // The shader's own functions first; when none of them takes these
        // arguments, the built-in of the name (GLSL 3.30: a shader's overload
        // adds to the built-in's, it does not hide them -- dilc review
        // 2026-10-19).
        std::vector<Func*> cands;
        for (Func* f : callable)
            if (f->name == w)
                cands.push_back(f);
        if (!cands.empty() && (pick_overload(cands, a) || !is_builtin_function_name(w)))
        {
            ExprP e = make_user_call(cands, std::move(a), line, w);
            TokenFact f;
            f.pos  = pos;
            f.kind = TokenFact::UserFn;
            f.fn   = e->fn;
            facts.push_back(f);
            return e;
        }
        ExprP e = make_builtin(w, std::move(a), line);
        TokenFact f;
        f.pos  = pos;
        f.kind = TokenFact::Builtin;
        f.name = e->name;
        if (!e->args.empty())
            f.arg = e->args[0]->type;
        facts.push_back(f);
        return e;
    }

    // The overload of `cands` a call with `a` picks: an exact match, else the
    // first that converts; null when none does.
    Func* pick_overload(const std::vector<Func*>& cands, const std::vector<ExprP>& a)
    {
        Func* pick = nullptr;
        for (int pass = 0; pass < 2 && !pick; ++pass)
            for (Func* f : cands)
            {
                if (f->params.size() != a.size())
                    continue;
                bool ok = true;
                for (size_t i = 0; i < a.size() && ok; ++i)
                {
                    const Type& pt = f->params[i]->type;
                    const Type& at = a[i]->type;
                    if (at == pt)
                        continue;
                    if (pass == 0 || f->params[i]->dir != ParamDir::In)
                        ok = false;
                    else
                        ok = !at.mat4 && !pt.mat4 && at.n == pt.n && implicit_ok(at.base, pt.base) &&
                             at.base != Base::Void;
                }
                if (ok)
                {
                    pick = f;
                    break;
                }
            }
        return pick;
    }

    static bool calls_function(const Expr& e, const Func* f)
    {
        if (e.kind == Ek::Call && e.fn == f)
            return true;
        for (const ExprP& a : e.args)
            if (a && calls_function(*a, f))
                return true;
        return false;
    }

    ExprP make_user_call(const std::vector<Func*>& cands, std::vector<ExprP> a, int line, const std::string& w)
    {
        Func* pick = pick_overload(cands, a);
        if (!pick)
        {
            std::string sig;
            for (size_t i = 0; i < a.size(); ++i)
                sig += (i ? ", " : "") + a[i]->type.name();
            fail(line, "no overload of `" + w + "` takes (" + sig + ")");
        }
        // fxc dies ("internal error: invalid access of unbound variable") on
        // a call of a function written inside an argument of another call of
        // the same function, after one of its `out` parameters:
        // `f(a, v, f(b, w, c))`. Refused on every target, so that a build
        // for Android does not hide what the Windows one cannot compile
        // (review 2026-11-12e).
        {
            bool after_out = false;
            for (size_t i = 0; i < a.size(); ++i)
            {
                if (after_out && calls_function(*a[i], pick))
                    fail(line, "`" + w + "` is called inside an argument of `" + w + "` itself, after its `out` "
                               "parameter: Direct3D's compiler fails on that; put the inner call in a variable first");
                if (pick->params[i]->dir == ParamDir::Out)
                    after_out = true;
            }
        }
        ExprP e = node(Ek::Call, pick->ret, line);
        e->fn   = pick;
        for (size_t i = 0; i < a.size(); ++i)
        {
            const Var& pv = *pick->params[i];
            if (pv.dir != ParamDir::In && !is_lvalue(*a[i]))
                fail(line, "argument " + std::to_string(i + 1) + " of `" + w + "` is an " +
                               (pv.dir == ParamDir::Out ? "`out`" : "`inout`") + " parameter and needs a variable");
            if (pv.dir == ParamDir::In)
                a[i] = coerce(std::move(a[i]), pv.type, line, "an argument");
            e->args.push_back(std::move(a[i]));
        }
        return e;
    }

    // The first `k` components of the argument `x` whose source range is
    // `r`, for a constructor that consumes it only in part: a Swizzle in the
    // tree, and `(x).xy` in the HLSL rewrite (fxc refuses `float3(v2, v2)`
    // and does not take a vector where a scalar cast is written).
    ExprP take_first(ExprP x, int k, const std::pair<size_t, size_t>* r, int line)
    {
        static const char* const kComp = "xyzw";
        if (r)
            wraps.push_back({ r->first, r->second, "(", ")." + std::string(kComp, (size_t)k) });
        return make_swizzle(std::move(x), std::string(kComp, (size_t)k), line);
    }

    ExprP make_ctor(const Type& ty, std::vector<ExprP> a, int line,
                    const std::vector<std::pair<size_t, size_t>>& ranges = {})
    {
        if (ty.mat4)
            fail(line, "mat4 cannot be constructed here");
        if (a.empty())
            fail(line, ty.name() + "() needs arguments");
        int total = 0;
        for (const ExprP& x : a)
        {
            if (x->type.mat4 || x->type.base == Base::Sampler || x->type.is_void())
                fail(line, "cannot make a " + ty.name() + " from a " + x->type.name());
            total += x->type.n;
        }
        auto range = [&](size_t i) { return i < ranges.size() ? &ranges[i] : nullptr; };
        if (ty.is_scalar())
        {
            if (a.size() != 1)
                fail(line, ty.name() + "() takes one argument");
            // float(v) is v's first component (GLSL ES 3.00 5.4.1).
            if (a[0]->type.n != 1)
                a[0] = take_first(std::move(a[0]), 1, range(0), line);
        }
        else if (a.size() == 1)
        {
            if (a[0]->type.n != 1 && a[0]->type.n < ty.n)
                fail(line, "cannot make a " + ty.name() + " from a " + a[0]->type.name());
        }
        else
        {
            // Arguments are consumed left to right, and only one that is not
            // used at all is an error (5.4.2): vec3(v2, v2) takes v2.x last.
            const int before_last = total - a.back()->type.n;
            if (total < ty.n || before_last >= ty.n)
                fail(line, ty.name() + "() needs " + std::to_string(ty.n) + " components, got " +
                               std::to_string(total) + (before_last >= ty.n ? " (an argument would be left unused)" : ""));
            if (total > ty.n)
                a.back() = take_first(std::move(a.back()), ty.n - before_last, range(a.size() - 1), line);
        }
        ExprP e = node(Ek::Ctor, ty, line);
        for (ExprP& x : a)
            e->args.push_back(std::move(x));
        return e;
    }

    ExprP builtin_node(const std::string& name, Type ty, std::vector<ExprP> args, int line)
    {
        ExprP e = node(Ek::Builtin, ty, line);
        e->name = name;
        e->args = std::move(args);
        return e;
    }

    ExprP floaty(ExprP e, int line, const std::string& fn)
    {
        if (e->type.mat4 || !e->type.is_numeric())
            fail(line, "`" + fn + "` takes numbers, not a " + e->type.name());
        return convert_base(std::move(e), Base::Float);
    }

    ExprP make_builtin(const std::string& w, std::vector<ExprP> a, int line)
    {
        static const std::set<std::string> f1 = { "floor", "ceil", "fract", "sqrt", "inversesqrt", "exp", "log", "exp2",
                                                  "log2", "sin", "cos", "tan", "asin", "acos", "sinh", "cosh", "tanh",
                                                  "radians", "degrees", "trunc", "round", "normalize", "dFdx", "dFdy",
                                                  // dilc review 2026-10-19
                                                  "roundEven", "asinh", "acosh", "atanh", "fwidth" };
        auto arity = [&](size_t k) {
            if (a.size() != k)
                fail(line, "`" + w + "` takes " + std::to_string(k) + " argument" + (k == 1 ? "" : "s") + ", got " +
                               std::to_string(a.size()));
        };
        const Type F{ Base::Float, 1, false };

        if (f1.count(w) || (w == "atan" && a.size() == 1))
        {
            // A derivative exists only in a fragment stage. Accepted in a
            // vertex stage, dilc wrote OpDPdx under the Vertex execution model
            // -- invalid SPIR-V, silently -- and MSL that Metal refuses at app
            // start (dilc review 2026-10-18).
            if (vertex && (w == "dFdx" || w == "dFdy" || w == "fwidth"))
                fail(line, "`" + w + "` is a fragment stage's: a vertex has no neighbours "
                           "to take a derivative across");
            arity(1);
            ExprP x = floaty(std::move(a[0]), line, w);
            Type  rt = x->type;
            std::vector<ExprP> v;
            v.push_back(std::move(x));
            return builtin_node(w, rt, std::move(v), line);
        }
        // The bit casts (dilc review 2026-10-19).
        if (w == "floatBitsToInt" || w == "floatBitsToUint")
        {
            arity(1);
            ExprP x = floaty(std::move(a[0]), line, w);
            Type  rt = x->type.with_base(w == "floatBitsToInt" ? Base::Int : Base::UInt);
            std::vector<ExprP> v;
            v.push_back(std::move(x));
            return builtin_node(w, rt, std::move(v), line);
        }
        if (w == "intBitsToFloat" || w == "uintBitsToFloat")
        {
            arity(1);
            const Base want = w == "intBitsToFloat" ? Base::Int : Base::UInt;
            if (a[0]->type.mat4 || !(a[0]->type.base == want || (want == Base::UInt && a[0]->type.base == Base::Int)))
                fail(line, "`" + w + "` takes " + (want == Base::Int ? "an int" : "a uint") +
                               " or a vector of them, not a " + a[0]->type.name());
            ExprP x = convert_base(std::move(a[0]), want);
            Type  rt = x->type.with_base(Base::Float);
            std::vector<ExprP> v;
            v.push_back(std::move(x));
            return builtin_node(w, rt, std::move(v), line);
        }
        // modf(x, out i): the fraction, the whole part written to `i`.
        if (w == "modf")
        {
            arity(2);
            ExprP x = floaty(std::move(a[0]), line, w);
            if (!is_lvalue(*a[1]) || a[1]->type != x->type)
                fail(line, "the second argument of `modf` is an `out " + x->type.name() +
                               "`: it needs a variable of that type");
            Type rt = x->type;
            std::vector<ExprP> v;
            v.push_back(std::move(x));
            v.push_back(std::move(a[1]));
            return builtin_node(w, rt, std::move(v), line);
        }
        if (w == "abs" || w == "sign")
        {
            arity(1);
            if (a[0]->type.mat4 || !a[0]->type.is_numeric() || a[0]->type.base == Base::UInt)
                fail(line, "`" + w + "` takes a float or an int, not a " + a[0]->type.name());
            Type rt = a[0]->type;
            std::vector<ExprP> v;
            v.push_back(std::move(a[0]));
            return builtin_node(w, rt, std::move(v), line);
        }
        if (w == "length")
        {
            arity(1);
            ExprP x = floaty(std::move(a[0]), line, w);
            std::vector<ExprP> v;
            v.push_back(std::move(x));
            return builtin_node(w, F, std::move(v), line);
        }
        if (w == "isnan" || w == "isinf")
        {
            arity(1);
            ExprP x = floaty(std::move(a[0]), line, w);
            Type  rt = x->type.with_base(Base::Bool);
            std::vector<ExprP> v;
            v.push_back(std::move(x));
            return builtin_node(w, rt, std::move(v), line);
        }
        if (w == "pow" || w == "atan" || w == "distance" || w == "reflect" || w == "dot" || w == "cross")
        {
            arity(2);
            ExprP x = floaty(std::move(a[0]), line, w);
            ExprP y = floaty(std::move(a[1]), line, w);
            if (x->type != y->type)
                fail(line, "`" + w + "` takes two arguments of one type, got a " + x->type.name() + " and a " +
                               y->type.name());
            if (w == "cross" && x->type.n != 3)
                fail(line, "`cross` takes vec3s");
            if (w == "reflect" && x->type.n == 1)
                fail(line, "`reflect` takes vectors");
            Type rt = x->type;
            std::string nm = w == "atan" ? "atan2" : w;
            if (w == "distance" || w == "dot")
                rt = F;
            std::vector<ExprP> v;
            v.push_back(std::move(x));
            v.push_back(std::move(y));
            return builtin_node(nm, rt, std::move(v), line);
        }
        if (w == "step")
        {
            arity(2);
            ExprP e = floaty(std::move(a[0]), line, w);
            ExprP x = floaty(std::move(a[1]), line, w);
            const Type rt = x->type;
            if (e->type.n != 1 && e->type.n != rt.n)
                fail(line, "`step` takes a float or a matching vector as its edge");
            std::vector<ExprP> v;
            v.push_back(splat(std::move(e), rt.n));
            v.push_back(std::move(x));
            return builtin_node(w, rt, std::move(v), line);
        }
        if (w == "mod")
        {
            arity(2);
            ExprP x = floaty(std::move(a[0]), line, w);
            ExprP y = floaty(std::move(a[1]), line, w);
            const Type rt = x->type;
            if (y->type.n != 1 && y->type.n != rt.n)
                fail(line, "`mod` takes a float or a matching vector as its divisor");
            std::vector<ExprP> v;
            v.push_back(std::move(x));
            v.push_back(splat(std::move(y), rt.n));
            return builtin_node(w, rt, std::move(v), line);
        }
        if (w == "min" || w == "max")
        {
            arity(2);
            if (a[0]->type.mat4 || a[1]->type.mat4 || !a[0]->type.is_numeric() || !a[1]->type.is_numeric())
                fail(line, "`" + w + "` takes numbers");
            const Base cb = common_base(a[0]->type.base, a[1]->type.base, line, "bad `" + w + "`");
            const int  n  = a[0]->type.n;
            if (a[1]->type.n != 1 && a[1]->type.n != n)
                fail(line, "`" + w + "` takes a number or a matching vector as its second argument");
            ExprP x = convert_base(std::move(a[0]), cb);
            ExprP y = splat(convert_base(std::move(a[1]), cb), n);
            Type  rt = x->type;
            std::vector<ExprP> v;
            v.push_back(std::move(x));
            v.push_back(std::move(y));
            return builtin_node(w, rt, std::move(v), line);
        }
        if (w == "clamp")
        {
            arity(3);
            for (const ExprP& x : a)
                if (x->type.mat4 || !x->type.is_numeric())
                    fail(line, "`clamp` takes numbers");
            Base cb = common_base(a[0]->type.base, a[1]->type.base, line, "bad `clamp`");
            cb      = common_base(cb, a[2]->type.base, line, "bad `clamp`");
            const int n = a[0]->type.n;
            for (int i = 1; i < 3; ++i)
                if (a[(size_t)i]->type.n != 1 && a[(size_t)i]->type.n != n)
                    fail(line, "`clamp` takes numbers or matching vectors as its limits");
            std::vector<ExprP> v;
            v.push_back(convert_base(std::move(a[0]), cb));
            v.push_back(splat(convert_base(std::move(a[1]), cb), n));
            v.push_back(splat(convert_base(std::move(a[2]), cb), n));
            Type rt = v[0]->type;
            return builtin_node(w, rt, std::move(v), line);
        }
        if (w == "mix")
        {
            arity(3);
            ExprP x = floaty(std::move(a[0]), line, w);
            ExprP y = floaty(std::move(a[1]), line, w);
            if (a[2]->type.base == Base::Bool)
                fail(line, "`mix` with a bool selector is not translated");
            ExprP k = floaty(std::move(a[2]), line, w);
            if (x->type != y->type || (k->type.n != 1 && k->type.n != x->type.n))
                fail(line, "`mix` takes two values of one type and a float or a matching vector");
            Type rt = x->type;
            std::vector<ExprP> v;
            v.push_back(std::move(x));
            v.push_back(std::move(y));
            v.push_back(splat(std::move(k), rt.n));
            return builtin_node(w, rt, std::move(v), line);
        }
        if (w == "smoothstep")
        {
            arity(3);
            ExprP e0 = floaty(std::move(a[0]), line, w);
            ExprP e1 = floaty(std::move(a[1]), line, w);
            ExprP x  = floaty(std::move(a[2]), line, w);
            const Type rt = x->type;
            if ((e0->type.n != 1 && e0->type.n != rt.n) || (e1->type.n != 1 && e1->type.n != rt.n))
                fail(line, "`smoothstep` takes floats or matching vectors as its edges");
            std::vector<ExprP> v;
            v.push_back(splat(std::move(e0), rt.n));
            v.push_back(splat(std::move(e1), rt.n));
            v.push_back(std::move(x));
            return builtin_node(w, rt, std::move(v), line);
        }
        if (w == "fma" || w == "faceforward")
        {
            arity(3);
            ExprP x = floaty(std::move(a[0]), line, w);
            ExprP y = floaty(std::move(a[1]), line, w);
            ExprP z = floaty(std::move(a[2]), line, w);
            if (x->type != y->type || x->type != z->type)
                fail(line, "`" + w + "` takes three arguments of one type");
            Type rt = x->type;
            std::vector<ExprP> v;
            v.push_back(std::move(x));
            v.push_back(std::move(y));
            v.push_back(std::move(z));
            return builtin_node(w, rt, std::move(v), line);
        }
        if (w == "refract")
        {
            arity(3);
            ExprP i = floaty(std::move(a[0]), line, w);
            ExprP n = floaty(std::move(a[1]), line, w);
            ExprP e = floaty(std::move(a[2]), line, w);
            if (i->type != n->type || e->type != F || i->type.n == 1)
                fail(line, "`refract` takes two vectors and a float");
            Type rt = i->type;
            std::vector<ExprP> v;
            v.push_back(std::move(i));
            v.push_back(std::move(n));
            v.push_back(std::move(e));
            return builtin_node(w, rt, std::move(v), line);
        }
        fail(line, "`" + w + "` is not a function of the ShaderEffect subset (and not one of the shader's own, "
                   "which must be written before they are called)");
    }

    //-- statements ----------------------------------------------------------

    bool starts_type() const
    {
        Type ty;
        const Tok& k = peek();
        if (k.kind != Tok::Ident)
            return false;
        if (k.text == "const" || k.text == "lowp" || k.text == "mediump" || k.text == "highp")
            return true;
        if (!is_type_name(k.text, ty, opt.builtin))
            return false;
        // `float(x)` is a constructor in an expression; a declaration names something.
        return peek(1).kind == Tok::Ident;
    }

    StmtP stmt_node(Sk k, int line)
    {
        StmtP s(new Stmt);
        s->kind = k;
        s->line = line;
        return s;
    }

    StmtP parse_decl_stmt()
    {
        const int line = peek().line;
        bool      is_const = false;
        for (;;)
        {
            if (accept("const"))
                is_const = true;
            else if (is("lowp") || is("mediump") || is("highp"))
                ++p;
            else
                break;
        }
        Type ty;
        const std::string tn = expect_ident("a type");
        if (!is_type_name(tn, ty, opt.builtin) || ty.is_void() || ty.base == Base::Sampler)
            fail(line, "`" + tn + "` is not a type a variable can have");
        StmtP s = stmt_node(Sk::Decl, line);
        for (;;)
        {
            const int         nl   = peek().line;
            const std::string name = expect_ident("a variable name");
            if (is("["))
                fail(nl, "arrays are outside the ShaderEffect subset");
            ExprP init;
            if (accept("="))
            {
                init = parse_assign();
                init = coerce(std::move(init), ty, nl, "an initialiser");
                if (is_const)
                    require_constant(*init, name, nl);
            }
            else if (is_const)
                fail(nl, "a `const` needs an initialiser");
            Var* v     = new_var(name, ty, Storage::Local, nl);
            v->is_const = is_const;
            v->init    = std::move(init);
            declare(v);
            cur->locals.push_back(v);
            s->vars.push_back(v);
            if (!accept(","))
                break;
        }
        expect(";");
        return s;
    }

    // Whether `e` is a constant expression (GLSL ES 3.00 4.3.3): literals,
    // const variables (whose initialisers were constant, see below), and
    // operators, constructors, swizzles and built-in calls over them --
    // not a derivative, not a sampling, not a call of the shader's own.
    static bool constant(const Expr& e)
    {
        switch (e.kind)
        {
        case Ek::Lit:
            return true;
        case Ek::Var:
            return e.var->is_const && (e.var->storage == Storage::Local || e.var->storage == Storage::Global);
        case Ek::Builtin:
            if (e.name == "dFdx" || e.name == "dFdy" || e.name == "fwidth" || e.name == "modf")
                return false;
            break;
        case Ek::Unary:
        case Ek::Binary:
        case Ek::Logic:
        case Ek::Cond:
        case Ek::Ctor:
        case Ek::Convert:
        case Ek::Splat:
        case Ek::Swizzle:
        case Ek::Index:
            break;
        default:
            return false;
        }
        for (const ExprP& a : e.args)
            if (a && !constant(*a))
                return false;
        return true;
    }

    // GLSL's rule for `const`: the initialiser is a constant expression
    // (glslang refuses `const float k = u0 * 2.0;` at both scopes); dilc
    // accepted it and dropped the qualifier on GL (dilc review 2026-10-19).
    void require_constant(const Expr& init, const std::string& name, int line)
    {
        if (!constant(init))
            fail(line, "`" + name + "` is `const`, so its initialiser must be a constant expression "
                       "(numbers, other consts, operators and built-ins over them); drop `const` "
                       "to compute it");
    }

    // Whether `e` is made of constants alone, as far as a compiler that folds
    // them can tell: literals, `const` variables, and operators, constructors
    // and built-ins over those.
    static bool all_constants(const Expr& e)
    {
        switch (e.kind)
        {
        case Ek::Lit: return true;
        case Ek::Var:
            // A uniform is read-only too, but no constant.
            return e.var && e.var->is_const && (e.var->storage == Storage::Local || e.var->storage == Storage::Global);
        case Ek::Unary:
        case Ek::Binary:
        case Ek::Logic:
        case Ek::Cond:
        case Ek::Ctor:
        case Ek::Builtin:
        case Ek::Swizzle:
        case Ek::Index:
        case Ek::Convert:
        case Ek::Splat:
            for (const ExprP& a : e.args)
                if (a && !all_constants(*a))
                    return false;
            return true;
        default: return false;
        }
    }

    // fxc folds integer constants in floating point and converts the result
    // with a saturating cast: `2000000000 + 2000000000`, `100000 * 100000`,
    // `6u - 2770459353u` and `-3000000000u` all come out as 0x80000000, and a
    // uint product past 2^53 loses its low bits, where GLSL (and Direct3D's
    // own arithmetic at run time) wraps to the low 32 bits. One operand is
    // therefore handed through dil_keep_i1() or one of its kin, a function
    // that returns it: fxc's front end does not fold across the call, and its
    // optimiser, which does, wraps (review 2026-11-12e). `made` is the
    // operation, [first, last] the tokens of the operand to hand through.
    void keep_from_folding(const Expr& made, size_t first, size_t last)
    {
        if (made.type.base != Base::Int && made.type.base != Base::UInt)
            return;
        if (!all_constants(made))
            return;
        // Not what plainly fits (`-3`, `4 * 2`, `1 << 4`): nothing to go wrong there.
        long long v = 0;
        if (exact_value(made, v) && fits(made.type.base, v))
            return;
        // One function per type: a literal would fit an overload for int and one for uint alike.
        const Type&       ot   = made.args[0]->type;
        const std::string name = std::string(ot.base == Base::Int ? "dil_keep_i" : "dil_keep_u") + std::to_string(ot.n);
        wraps.push_back({ t[first].pos, t[last].end, name + "(", ")" });
    }

    static bool fits(Base b, long long v)
    {
        return b == Base::Int ? (v >= -2147483648LL && v <= 2147483647LL) : (v >= 0 && v <= 4294967295LL);
    }

    // The value of an integer expression of literals as mathematics has it
    // (no wrapping), when every step of it fits its own type; false for
    // anything else.
    static bool exact_value(const Expr& e, long long& v)
    {
        if (e.type.n != 1 || (e.type.base != Base::Int && e.type.base != Base::UInt))
            return false;
        if (e.kind == Ek::Lit)
        {
            v = e.i;
            return fits(e.type.base, v);
        }
        if (e.kind == Ek::Unary && e.op == "-")
        {
            long long x = 0;
            if (!exact_value(*e.args[0], x))
                return false;
            v = -x;
            return true;
        }
        // int(5u), uint(5): the same number when it fits both.
        if ((e.kind == Ek::Convert || e.kind == Ek::Ctor) && e.args.size() == 1 && e.args[0])
            return exact_value(*e.args[0], v) && fits(e.args[0]->type.base, v) && fits(e.type.base, v);
        if (e.kind == Ek::Binary && (e.op == "+" || e.op == "-" || e.op == "*" || e.op == "<<"))
        {
            long long x = 0, y = 0;
            if (!exact_value(*e.args[0], x) || !exact_value(*e.args[1], y))
                return false;
            if (!fits(e.args[0]->type.base, x) || !fits(e.args[1]->type.base, y))
                return false;
            if (e.op == "+")
                v = x + y;
            else if (e.op == "-")
                v = x - y;
            else if (e.op == "*")
            {
                // Both under 2^32 in size: a product in 64 bits only when one is small.
                if ((x > 2147483647LL || x < -2147483647LL) && (y > 2147483647LL || y < -2147483647LL))
                    return false;
                v = x * y;
            }
            else
            {
                if (y < 0 || y > 31 || x < 0)
                    return false;
                v = (long long)((unsigned long long)x << y);
            }
            return true;
        }
        return false;
    }

    ExprP parse_cond_expr(int line)
    {
        ExprP c = parse_expr();
        if (c->type != Type{ Base::Bool, 1, false })
            fail(line, "a condition must be a bool, not a " + c->type.name());
        return c;
    }

    StmtP parse_stmt()
    {
        const int  line = peek().line;
        const Nest level(*this, line);
        if (is("{"))
            return parse_block();
        if (accept(";"))
            return stmt_node(Sk::Empty, line);
        if (peek().kind == Tok::Ident)
        {
            const std::string& w = peek().text;
            if (w == "if")
            {
                ++p;
                expect("(");
                StmtP s = stmt_node(Sk::If, line);
                s->expr = parse_cond_expr(line);
                expect(")");
                s->then_s = scoped_stmt();
                if (peek().kind == Tok::Ident && peek().text == "else")
                {
                    ++p;
                    s->else_s = scoped_stmt();
                }
                return s;
            }
            if (w == "for")
            {
                ++p;
                expect("(");
                scopes.emplace_back();
                StmtP s = stmt_node(Sk::For, line);
                if (!accept(";"))
                {
                    if (starts_type())
                        s->init = parse_decl_stmt();
                    else
                    {
                        s->init       = stmt_node(Sk::Expr, line);
                        s->init->expr = parse_expr();
                        expect(";");
                    }
                }
                if (!is(";"))
                    s->expr = parse_cond_expr(line);
                expect(";");
                if (!is(")"))
                    s->step = parse_expr();
                expect(")");
                ++loop_depth;
                loops.push_back(nullptr);
                s->then_s = loop_body();
                loops.pop_back();
                --loop_depth;
                scopes.pop_back();
                return s;
            }
            if (w == "while")
            {
                ++p;
                expect("(");
                StmtP s = stmt_node(Sk::While, line);
                scopes.emplace_back();
                s->expr = parse_cond_expr(line);
                expect(")");
                ++loop_depth;
                loops.push_back(nullptr);
                s->then_s = loop_body();
                loops.pop_back();
                --loop_depth;
                scopes.pop_back();
                return s;
            }
            if (w == "do")
            {
                const size_t do_pos = peek().pos;
                ++p;
                StmtP  s = stmt_node(Sk::DoWhile, line);
                DoLoop me;
                ++loop_depth;
                loops.push_back(&me);
                s->then_s = scoped_stmt();
                loops.pop_back();
                --loop_depth;
                if (!(peek().kind == Tok::Ident && peek().text == "while"))
                    fail(peek().line, "expected `while` after the body of `do`");
                // fxc runs the first pass of a do-while outside the loop it
                // makes of the rest, and a `break` in that first pass (a
                // `return` too, inside a function it inlines) only skips to
                // the end of the body: the loop then goes on for one more
                // pass. `do { n++; if (c) break; } while (n < 3)` left n at 2
                // on Direct3D and at 1 everywhere else (review 2026-11-12e).
                DoLoopRange r;
                r.do_pos     = do_pos;
                r.while_pos  = peek().pos;
                ++p;
                r.cond_begin = peek().pos;
                expect("(");
                s->expr = parse_cond_expr(line);
                r.cond_end = peek().end;
                expect(")");
                r.semi_pos = peek().pos;
                expect(";");
                if (me.leaves)
                    do_loops.push_back(r);
                return s;
            }
            if (w == "return")
            {
                ++p;
                StmtP s = stmt_node(Sk::Return, line);
                if (!is(";"))
                {
                    if (cur->ret.is_void())
                        fail(line, "`" + cur->name + "` returns void, so `return` takes no value");
                    s->expr = coerce(parse_expr(), cur->ret, line, "the return value");
                }
                else if (!cur->ret.is_void())
                    fail(line, "`" + cur->name + "` must return a " + cur->ret.name());
                expect(";");
                for (DoLoop* d : loops)
                    if (d)
                        d->leaves = true;
                return s;
            }
            if (w == "break" || w == "continue" || w == "discard")
            {
                // Outside a loop there is nowhere for `break` to go: GLSL
                // forbids it, and the SPIR-V emitter would write a branch to
                // nothing (its break target only exists inside loop()).
                if (loop_depth == 0 && w != "discard")
                    fail(line, "`" + w + "` is only allowed inside a loop");
                // `discard` exists only in a fragment stage: GLSL forbids it in
                // a vertex shader, HLSL's error is a cryptic X4532, and the GL
                // backend would ship it to the device (review pass 2).
                if (vertex && w == "discard")
                    fail(line, "`discard` is a fragment stage's: a vertex stage has no fragment "
                               "to discard");
                if (w == "break" && !loops.empty() && loops.back())
                    loops.back()->leaves = true;
                ++p;
                expect(";");
                return stmt_node(w == "break" ? Sk::Break : w == "continue" ? Sk::Continue : Sk::Discard, line);
            }
            if (w == "switch" || w == "case" || w == "default" || w == "struct")
                fail(line, "`" + w + "` is outside the ShaderEffect subset");
            if (w == "precision")
            {
                while (!eof() && !is(";"))
                    ++p;
                expect(";");
                return stmt_node(Sk::Empty, line);
            }
        }
        if (starts_type())
            return parse_decl_stmt();
        StmtP s = stmt_node(Sk::Expr, line);
        s->expr = parse_expr();
        expect(";");
        return s;
    }

    StmtP scoped_stmt()
    {
        scopes.emplace_back();
        StmtP s = parse_stmt();
        scopes.pop_back();
        return s;
    }

    // The body of a `for` or `while`: GLSL (ES 3.00 / 3.30 6.3) gives the
    // loop's own declarations and a compound body ONE scope, so `for (int i
    // ...) { int i; }` is a redefinition (glslang), as dilc now says rather
    // than the device's compiler (dilc review 2026-10-19).
    StmtP loop_body()
    {
        if (is("{"))
            return parse_block(true);
        return parse_stmt();
    }

    // `same_scope`: the block's declarations go into the scope already open
    // (a function's parameters', a loop's).
    StmtP parse_block(bool same_scope = false)
    {
        const int line = peek().line;
        expect("{");
        if (!same_scope)
            scopes.emplace_back();
        StmtP s = stmt_node(Sk::Block, line);
        while (!is("}"))
        {
            if (eof())
                fail(peek().line, "the `{` at line " + std::to_string(line) + " is never closed");
            s->body.push_back(parse_stmt());
        }
        block_end = t[p].pos;
        ++p;
        if (!same_scope)
            scopes.pop_back();
        return s;
    }
    size_t block_end = 0;   // the byte offset of the `}` parse_block() last closed

    //-- declarations --------------------------------------------------------

    Type expect_type(const char* what)
    {
        const int         line = peek().line;
        const std::string tn   = expect_ident(what);
        Type              ty;
        if (!is_type_name(tn, ty, opt.builtin))
            fail(line, "`" + tn + "` is not a type of the ShaderEffect subset");
        return ty;
    }

    void parse_function(const Type& ret, const std::string& name, int line, size_t name_pos)
    {
        // The dil_ namespace is dilc's (see declare()); a FUNCTION named dil_*
        // would collide with the HLSL prelude's dil_mod/dil_tex helpers too.
        if (!opt.builtin && name.compare(0, 4, "dil_") == 0)
            fail(line, "`" + name + "` starts with `dil_`, which dilc reserves for the helpers "
                       "it writes around the shader; pick another name");
        check_name(name, line);
        // One namespace at global scope: a function cannot take the name of a
        // global variable or of the interface (glslang: "redeclaration of
        // existing name"; fxc X3003) -- dilc review 2026-10-19.
        if (scopes.size() >= 1 && scopes.front().count(name))
            fail(line, "`" + name + "` is predeclared as a variable; a function cannot take its name");
        if (scopes.size() >= 2 && scopes[1].count(name))
            fail(line, "`" + name + "` is already a global variable; a function cannot take its name");
        expect("(");
        std::vector<Var*> params;
        if (is("void") && is(")", 1))
            p += 1;
        else if (!is(")"))
        {
            for (;;)
            {
                ParamDir dir      = ParamDir::In;
                bool     is_const = false;
                for (;;)
                {
                    if (accept("in"))
                        dir = ParamDir::In;
                    else if (accept("out"))
                        dir = ParamDir::Out;
                    else if (accept("inout"))
                        dir = ParamDir::InOut;
                    else if (accept("const"))
                        is_const = true;
                    else if (is("lowp") || is("mediump") || is("highp"))
                        ++p;
                    else
                        break;
                }
                const int pl = peek().line;
                const Tok type_tok = peek();
                Type      pt = expect_type("a parameter type");
                if (pt.is_void() || pt.base == Base::Sampler)
                    fail(pl, "a parameter cannot be a " + pt.name());
                std::string pn = peek().kind == Tok::Ident ? t[p++].text : std::string();
                // fxc refuses an unnamed parameter (`float f(float);`, valid
                // GLSL): the HLSL rewrite names it (dilc review 2026-10-19).
                if (pn.empty())
                    wraps.push_back({ type_tok.pos, type_tok.end, "", " dil_p" + std::to_string(params.size()) });
                if (is("["))
                    fail(pl, "arrays are outside the ShaderEffect subset");
                Var* v     = new_var(pn, pt, Storage::Param, pl);
                v->dir     = dir;
                v->is_const = is_const && dir == ParamDir::In;
                params.push_back(v);
                if (!accept(","))
                    break;
            }
        }
        expect(")");

        // A prototype, or a definition of one.
        Func* f = nullptr;
        for (auto& e : sh.funcs)
        {
            if (e->name != name || e->params.size() != params.size())
                continue;
            bool same = true;
            for (size_t i = 0; i < params.size(); ++i)
                same = same && e->params[i]->type == params[i]->type && e->params[i]->dir == params[i]->dir;
            if (same)
            {
                f = e.get();
                break;
            }
        }
        if (f && f->ret != ret)
            fail(line, "`" + name + "` was declared with a different return type");
        if (f && f->defined && !is(";"))
            fail(line, "`" + name + "` is defined twice");
        const bool fresh = !f;
        const bool proto = is(";");
        if (!f)
        {
            sh.funcs.emplace_back(new Func);
            f         = sh.funcs.back().get();
            f->name   = name;
            f->ret    = ret;
            f->line   = line;
            f->params = params;
        }
        else if (!proto)
            // The definition's own names. Only the definition's: a prototype
            // AFTER the definition left the Func holding Vars its body never
            // uses -- a crash in the MSL emitter, invalid SPIR-V, a GL text
            // naming the wrong parameter (dilc review 2026-10-19).
            f->params = params;
        {
            TokenFact fact;
            fact.pos  = name_pos;
            fact.kind = TokenFact::UserFn;
            fact.fn   = f;
            facts.push_back(fact);
        }

        if (accept(";"))
        {
            if (fresh)
                callable.push_back(f);
            return;
        }
        if (!is("{"))
            fail(peek().line, "expected `{` or `;` after the parameters of `" + name + "`");
        cur = f;
        scopes.emplace_back();
        for (Var* v : f->params)
            if (!v->name.empty())
                declare(v);
        // The parameters and the body are one scope (GLSL 4.2.2): `float
        // f(float x) { float x; }` is a redefinition (dilc review 2026-10-19).
        f->body    = parse_block(true);
        f->defined = true;
        f->body_end = block_end;
        scopes.pop_back();
        cur = nullptr;
        if (fresh)
            callable.push_back(f);
        if (name == "main")
        {
            if (!ret.is_void() || !f->params.empty())
                fail(line, "main must be `void main()`");
            sh.main = f;
        }
    }

    void parse_global()
    {
        const int line = peek().line;
        bool      is_const = false, uniform = false, in = false, out = false;
        int       location = -1, binding = -1;
        for (;;)
        {
            if (accept("const"))
                is_const = true;
            else if (is("uniform"))
            {
                ++p;
                uniform = true;
            }
            else if (is("in") && opt.builtin)
            {
                ++p;
                in = true;
            }
            else if (is("out") && opt.builtin)
            {
                ++p;
                out = true;
            }
            else if (is("layout"))
            {
                ++p;
                expect("(");
                for (;;)
                {
                    const std::string key = expect_ident("a layout qualifier");
                    int               val = -1;
                    if (accept("="))
                    {
                        if (peek().kind != Tok::Number)
                            fail(peek().line, "expected a number after `" + key + " =`");
                        val = atoi(t[p++].text.c_str());
                    }
                    if (key == "location")
                        location = val;
                    else if (key == "binding")
                        binding = val;
                    else if (key != "set")
                        fail(line, "the layout qualifier `" + key + "` is not supported");
                    if (!accept(","))
                        break;
                }
                expect(")");
            }
            else if (is("lowp") || is("mediump") || is("highp"))
                ++p;
            else if (is("in") || is("out"))
                fail(line, "`" + peek().text + "` declarations are outside the ShaderEffect subset: " +
                               (vertex ? std::string("the vertex stage reads dil_Vertex and dil_MultiTexCoord0 and "
                                                     "writes dil_TexCoord0 and gl_Position")
                                       : std::string("the shader reads dil_TexCoord0 and writes fColor")));
            else
                break;
        }
        if (is("struct"))
            fail(line, "`struct` is outside the ShaderEffect subset");
        const Type ty = expect_type("a type");
        const int  nl = peek().line;
        const size_t name_pos = peek().pos;
        const std::string name = expect_ident("a name");
        if (is("("))
        {
            if (is_const || uniform || in || out)
                fail(line, "a function cannot be declared `const`, `uniform`, `in` or `out`");
            parse_function(ty, name, nl, name_pos);
            return;
        }
        std::string nm = name;
        for (;;)
        {
            if (is("["))
                fail(nl, "arrays are outside the ShaderEffect subset");
            if (ty.is_void())
                fail(nl, "a variable cannot be void");
            Var* v;
            if (ty.base == Base::Sampler)
            {
                if (!uniform)
                    fail(nl, "a sampler must be a `uniform`");
                v          = new_var(nm, ty, Storage::Sampler, nl);
                v->binding = binding >= 0 ? binding : next_sampler;
                next_sampler = v->binding + 1;
            }
            else if (uniform)
            {
                v         = new_var(nm, ty, Storage::Uniform, nl);
                v->member = next_uniform++;
                v->is_const = true;
            }
            else if (in)
            {
                v           = new_var(nm, ty, Storage::Input, nl);
                v->location = location >= 0 ? location : next_in;
                next_in     = v->location + 1;
                v->is_const = true;
            }
            else if (out)
            {
                v           = new_var(nm, ty, Storage::Output, nl);
                v->location = location >= 0 ? location : next_out;
                next_out    = v->location + 1;
            }
            else
            {
                v           = new_var(nm, ty, Storage::Global, nl);
                v->is_const = is_const;
            }
            if (accept("="))
            {
                if (uniform || in || out)
                    fail(nl, "a `uniform`, `in` or `out` cannot have an initialiser");
                cur = nullptr;
                v->init = coerce(parse_assign(), ty, nl, "an initialiser");
                if (is_const)
                    require_constant(*v->init, nm, nl);
            }
            else if (is_const)
                fail(nl, "a `const` needs an initialiser");
            declare(v);
            sh.globals.push_back(v);
            if (!accept(","))
                break;
            nm = expect_ident("a name");
        }
        expect(";");
    }

    void predeclare()
    {
        scopes.emplace_back();   // the predeclared names
        if (opt.builtin)
        {
            if (vertex)
            {
                Var* v      = new_var("gl_Position", Type{ Base::Float, 4, false }, Storage::Output, 0);
                v->position = true;
                scopes.back()[v->name] = v;
                sh.globals.push_back(v);
            }
        }
        else if (vertex)
        {
            // A ShaderEffect's vertex stage.
            Var* pos    = new_var("dil_Vertex", Type{ Base::Float, 4, false }, Storage::Input, 0);
            pos->location = 0;
            pos->is_const = true;
            Var* tc     = new_var("dil_MultiTexCoord0", Type{ Base::Float, 2, false }, Storage::Input, 0);
            tc->location = 1;
            tc->is_const = true;
            Var* gp     = new_var("gl_Position", Type{ Base::Float, 4, false }, Storage::Output, 0);
            gp->position = true;
            Var* out    = new_var("dil_TexCoord0", Type{ Base::Float, 2, false }, Storage::Output, 0);
            out->location = 0;
            Type m4{ Base::Float, 4, false };
            m4.mat4 = true;
            Var* mat    = new_var("dil_Matrix", m4, Storage::Uniform, 0);
            mat->is_const = true;
            Var* op     = new_var("dil_Opacity", Type{ Base::Float, 1, false }, Storage::EffectOpacity, 0);
            op->is_const = true;
            for (Var* v : { pos, tc, gp, out, mat, op })
            {
                scopes.back()[v->name] = v;
                sh.globals.push_back(v);
            }
            for (int i = 0; i < 8; ++i)
            {
                Var* u      = new_var("u" + std::to_string(i), Type{ Base::Float, 1, false }, Storage::EffectU, 0);
                u->index    = i;
                u->is_const = true;
                scopes.back()[u->name] = u;
                sh.globals.push_back(u);
            }
            if (opt.iface)
                for (const EffectUniform& eu : opt.iface->uniforms)
                {
                    own_name(eu.name, eu.line);
                    Var* u      = new_var(eu.name, Type{ Base::Float, eu.n, false }, Storage::EffectU, eu.line);
                    u->index    = eu.offset;
                    u->is_const = true;
                    scopes.back()[u->name] = u;
                    sh.globals.push_back(u);
                }
        }
        else
        {
            Var* uv     = new_var("dil_TexCoord0", Type{ Base::Float, 2, false }, Storage::Input, 0);
            uv->location = 0;
            uv->is_const = true;
            Var* fc     = new_var("fColor", Type{ Base::Float, 4, false }, Storage::Output, 0);
            fc->location = 0;
            Var* src    = new_var("source", Type{ Base::Sampler, 1, false }, Storage::Sampler, 0);
            src->binding = 0;
            Var* op     = new_var("dil_Opacity", Type{ Base::Float, 1, false }, Storage::EffectOpacity, 0);
            op->is_const = true;
            for (Var* v : { uv, fc, src, op })
            {
                scopes.back()[v->name] = v;
                sh.globals.push_back(v);
            }
            for (int i = 0; i < 8; ++i)
            {
                Var* u      = new_var("u" + std::to_string(i), Type{ Base::Float, 1, false }, Storage::EffectU, 0);
                u->index    = i;
                u->is_const = true;
                scopes.back()[u->name] = u;
                sh.globals.push_back(u);
            }
            // Its own, laid out by effect_interface().
            if (opt.iface)
            {
                for (const EffectUniform& eu : opt.iface->uniforms)
                {
                    own_name(eu.name, eu.line);
                    Var* u      = new_var(eu.name, Type{ Base::Float, eu.n, false }, Storage::EffectU, eu.line);
                    u->index    = eu.offset;
                    u->is_const = true;
                    scopes.back()[u->name] = u;
                    sh.globals.push_back(u);
                }
                for (const EffectSampler& es : opt.iface->samplers)
                {
                    own_name(es.name, es.line);
                    Var* s     = new_var(es.name, Type{ Base::Sampler, 1, false }, Storage::Sampler, es.line);
                    s->binding = 2 + es.slot;
                    scopes.back()[s->name] = s;
                    sh.globals.push_back(s);
                }
            }
        }
        scopes.emplace_back();   // the shader's own globals
    }

    // A ShaderEffect's own uniform or sampler name: the checks declare()
    // makes, which predeclare() bypassed -- `uniform float main;` became
    // `#define main (uU[0].x)` on GL (dilc review 2026-10-19).
    void own_name(const std::string& name, int line)
    {
        check_name(name, line);
        if (name == "main")
            fail(line, "`main` is the shader's entry point; a uniform cannot take its name");
        if (scopes.back().count(name))
            fail(line, "`" + name + "` is part of the ShaderEffect's interface "
                       "(dil_TexCoord0, fColor, source, dil_Opacity, u0..u7) and cannot be "
                       "redeclared; pick another name");
    }

    //-- whole-shader checks (dilc review 2026-10-19) ------------------------

    // Every Ek::Call under `e` (and under a statement), in order.
    static void calls_in(const Expr& e, std::vector<const Expr*>& out)
    {
        if (e.kind == Ek::Call)
            out.push_back(&e);
        for (const ExprP& a : e.args)
            if (a)
                calls_in(*a, out);
    }
    static void calls_in(const Stmt& s, std::vector<const Expr*>& out)
    {
        for (const StmtP& c : s.body)
            if (c)
                calls_in(*c, out);
        for (const Var* v : s.vars)
            if (v->init)
                calls_in(*v->init, out);
        for (const Expr* e : { s.expr.get(), s.step.get() })
            if (e)
                calls_in(*e, out);
        for (const Stmt* c : { s.then_s.get(), s.else_s.get(), s.init.get() })
            if (c)
                calls_in(*c, out);
    }

    // A call that is never resolved by a body: the GL text failed to link on
    // the device (an Android app-start failure); only SPIR-V and MSL said so.
    void check_defined()
    {
        auto check = [&](const Expr* c) {
            if (!c->fn->defined)
                fail(c->line, "`" + c->fn->name + "` is called but never defined: a prototype needs "
                              "a body somewhere in the shader");
        };
        for (const auto& f : sh.funcs)
            if (f->body)
            {
                std::vector<const Expr*> cs;
                calls_in(*f->body, cs);
                for (const Expr* c : cs)
                    check(c);
            }
        for (const Var* v : sh.globals)
            if (v->init)
            {
                std::vector<const Expr*> cs;
                calls_in(*v->init, cs);
                for (const Expr* c : cs)
                    check(c);
            }
    }

    // GLSL forbids recursion, direct or not. A prototype makes a function
    // callable before its body, so `f -> f` or `f -> g -> f` parsed; SPIR-V's
    // validator, GL's linker and fxc then refused (or dilc wrote the module).
    void check_recursion()
    {
        std::map<const Func*, std::vector<const Expr*>> calls;
        for (const auto& f : sh.funcs)
            if (f->body)
                calls_in(*f->body, calls[f.get()]);
        std::map<const Func*, int> state;   // 0 unseen, 1 on the path, 2 done
        std::vector<const Func*>   path;
        std::function<void(const Func*)> visit = [&](const Func* f) {
            state[f] = 1;
            path.push_back(f);
            for (const Expr* c : calls[f])
            {
                const Func* g = c->fn;
                if (state[g] == 1)
                {
                    std::string chain;
                    bool        on = false;
                    for (const Func* q : path)
                    {
                        on = on || q == g;
                        if (on)
                            chain += "`" + q->name + "` -> ";
                    }
                    chain += "`" + g->name + "`";
                    fail(c->line, "recursion (" + chain + "): GLSL forbids a function that calls "
                                  "itself, directly or through others");
                }
                if (state[g] == 0)
                    visit(g);
            }
            path.pop_back();
            state[f] = 2;
        };
        for (const auto& f : sh.funcs)
            if (state[f.get()] == 0)
                visit(f.get());
    }

    // Whether calling `f` does anything but compute its value: it has an
    // `out`/`inout` parameter, writes a module-scope variable or an output,
    // discards, or calls a function that does. The name of the effect, for
    // the message ("writes `counter`"); empty when `f` is pure.
    std::map<const Func*, std::string> impure_memo;
    static const Var* written_base(const Expr& lv)
    {
        const Expr* b = &lv;
        while (b->kind == Ek::Swizzle || b->kind == Ek::Index)
            b = b->args[0].get();
        return b->kind == Ek::Var ? b->var : nullptr;
    }
    static bool global_storage(const Var* v)
    {
        return v && (v->storage == Storage::Global || v->storage == Storage::Output);
    }
    std::string effect_of(const Expr& e)
    {
        if (e.kind == Ek::Assign || e.kind == Ek::IncDec || (e.kind == Ek::Builtin && e.name == "modf"))
        {
            const Var* v = written_base(e.kind == Ek::Builtin ? *e.args[1] : *e.args[0]);
            if (global_storage(v))
                return "writes `" + v->name + "`";
        }
        if (e.kind == Ek::Call)
        {
            const std::string why = impure(e.fn);
            if (!why.empty())
                return "calls `" + e.fn->name + "`, which " + why;
            for (size_t i = 0; i < e.args.size(); ++i)
                if (e.fn->params[i]->dir != ParamDir::In && global_storage(written_base(*e.args[i])))
                    return "writes `" + written_base(*e.args[i])->name + "` through `" + e.fn->name + "`";
        }
        for (const ExprP& a : e.args)
            if (a)
            {
                std::string why = effect_of(*a);
                if (!why.empty())
                    return why;
            }
        return std::string();
    }
    std::string effect_of(const Stmt& s)
    {
        if (s.kind == Sk::Discard)
            return "discards";
        for (const StmtP& c : s.body)
            if (c)
            {
                std::string why = effect_of(*c);
                if (!why.empty())
                    return why;
            }
        for (const Var* v : s.vars)
            if (v->init)
            {
                std::string why = effect_of(*v->init);
                if (!why.empty())
                    return why;
            }
        for (const Expr* e : { s.expr.get(), s.step.get() })
            if (e)
            {
                std::string why = effect_of(*e);
                if (!why.empty())
                    return why;
            }
        for (const Stmt* c : { s.then_s.get(), s.else_s.get(), s.init.get() })
            if (c)
            {
                std::string why = effect_of(*c);
                if (!why.empty())
                    return why;
            }
        return std::string();
    }
    std::string impure(const Func* f)
    {
        auto it = impure_memo.find(f);
        if (it != impure_memo.end())
            return it->second;
        impure_memo[f] = std::string();   // recursion is refused before this runs
        std::string why;
        for (const Var* v : f->params)
            if (v->dir != ParamDir::In)
            {
                why = "has the `" + std::string(v->dir == ParamDir::Out ? "out" : "inout") + "` parameter" +
                      (v->name.empty() ? std::string() : " `" + v->name + "`");
                break;
            }
        if (why.empty() && f->body)
            why = effect_of(*f->body);
        impure_memo[f] = why;
        return why;
    }

    // The pass-2 refusal of a side effect behind `?:`, `&&` and `||`
    // (Direct3D evaluates both sides) saw assignments only; a call that
    // writes a global, has out parameters or discards ran on D3D and not
    // elsewhere. Run once every body is known, so a prototype's callee
    // counts too (user decision, dilc review 2026-10-19).
    void check_conditional_calls(const Expr& e)
    {
        auto refuse = [&](const Expr& side, const char* where) {
            std::vector<const Expr*> cs;
            calls_in(side, cs);
            for (const Expr* c : cs)
            {
                std::string why = impure(c->fn);
                if (why.empty())
                    for (size_t i = 0; i < c->args.size() && why.empty(); ++i)
                        if (c->fn->params[i]->dir != ParamDir::In)
                            why = "has an `out` parameter";
                if (!why.empty())
                    fail(e.line, std::string(where) + " calls `" + c->fn->name + "`, which " + why +
                                     ": Direct3D evaluates both arms of `?:` and both sides of `&&` and "
                                     "`||`, so the call would run even when it is not chosen; write an "
                                     "if/else statement");
            }
        };
        if (e.kind == Ek::Cond)
        {
            refuse(*e.args[1], "an arm of `?:`");
            refuse(*e.args[2], "an arm of `?:`");
        }
        if (e.kind == Ek::Logic)
            refuse(*e.args[1], ("the right side of `" + e.op + "`").c_str());
        for (const ExprP& a : e.args)
            if (a)
                check_conditional_calls(*a);
    }
    void check_conditional_calls(const Stmt& s)
    {
        for (const StmtP& c : s.body)
            if (c)
                check_conditional_calls(*c);
        for (const Var* v : s.vars)
            if (v->init)
                check_conditional_calls(*v->init);
        for (const Expr* e : { s.expr.get(), s.step.get() })
            if (e)
                check_conditional_calls(*e);
        for (const Stmt* c : { s.then_s.get(), s.else_s.get(), s.init.get() })
            if (c)
                check_conditional_calls(*c);
    }

    // Whether control can reach the end of `s` (and go on after it).
    // `discard_ends`: whether `discard` ends the path, as GLSL says; fxc
    // does not think so, and X3507s a function whose end only a discard
    // keeps from being reached.
    static bool loops_forever(const Stmt& s)
    {
        const Expr* c = s.expr.get();
        return !c || (c->kind == Ek::Lit && c->i != 0);
    }
    static bool breaks_out(const Stmt& s)   // a `break` that leaves the loop whose body is `s`
    {
        if (s.kind == Sk::Break)
            return true;
        if (s.kind == Sk::For || s.kind == Sk::While || s.kind == Sk::DoWhile)
            return false;
        for (const StmtP& c : s.body)
            if (c && breaks_out(*c))
                return true;
        for (const Stmt* c : { s.then_s.get(), s.else_s.get() })
            if (c && breaks_out(*c))
                return true;
        return false;
    }
    static bool continues(const Stmt& s)
    {
        if (s.kind == Sk::Continue)
            return true;
        if (s.kind == Sk::For || s.kind == Sk::While || s.kind == Sk::DoWhile)
            return false;
        for (const StmtP& c : s.body)
            if (c && continues(*c))
                return true;
        for (const Stmt* c : { s.then_s.get(), s.else_s.get() })
            if (c && continues(*c))
                return true;
        return false;
    }
    static bool falls_through(const Stmt& s, bool discard_ends)
    {
        switch (s.kind)
        {
        case Sk::Return:
        case Sk::Break:
        case Sk::Continue:
            return false;
        case Sk::Discard:
            return !discard_ends;
        case Sk::Block:
            for (const StmtP& c : s.body)
                if (c && !falls_through(*c, discard_ends))
                    return false;
            return true;
        case Sk::If:
            return !s.else_s || falls_through(*s.then_s, discard_ends) || falls_through(*s.else_s, discard_ends);
        case Sk::For:
        case Sk::While:
            return !loops_forever(s) || breaks_out(*s.then_s);
        case Sk::DoWhile:
            return breaks_out(*s.then_s) ||
                   (!loops_forever(s) && (falls_through(*s.then_s, discard_ends) || continues(*s.then_s)));
        default:
            return true;
        }
    }

    // A function that returns a value on some paths only: GLSL compiles it
    // (an undefined value), fxc refuses it (X3507) -- one message for every
    // backend instead (dilc review 2026-10-19). One whose end only a
    // `discard` guards gets a `return` on Direct3D, which needs it.
    void check_returns()
    {
        for (const auto& f : sh.funcs)
        {
            if (!f->body || f->ret.is_void())
                continue;
            if (falls_through(*f->body, true))
                fail(f->line, "`" + f->name + "` can reach its end without returning a " + f->ret.name() +
                                  " (Direct3D refuses that); end every path with a return");
            if (falls_through(*f->body, false) && f->body_end)
                wraps.push_back({ f->body_end, f->body_end + 1, "return (" + hlsl_type(f->ret) + ")0; ", "" });
        }
    }
    static std::string hlsl_type(const Type& t)
    {
        static const char* const sc[] = { "void", "bool", "int", "uint", "float", "float" };
        std::string s = sc[(int)t.base];
        return t.n == 1 ? s : s + std::to_string(t.n);
    }

    void check_unit()
    {
        check_defined();
        check_recursion();
        for (const auto& f : sh.funcs)
            if (f->body)
                check_conditional_calls(*f->body);
        for (const Var* v : sh.globals)
            if (v->init)
                check_conditional_calls(*v->init);
        check_returns();
    }

    void parse_unit()
    {
        predeclare();
        while (!eof())
        {
            if (accept("precision"))
            {
                while (!eof() && !is(";"))
                    ++p;
                expect(";");
                continue;
            }
            parse_global();
        }
        if (!sh.main)
            fail(1, "the shader has no `void main()`");
        check_unit();
    }
};

} // namespace

//-----------------------------------------------------------------------------
// A ShaderEffect's own interface
//-----------------------------------------------------------------------------

static bool effect_interface_impl(const std::string& glsl, EffectIface& out, std::string& stripped,
                                  std::string& error, bool vertex);

bool effect_interface(const std::string& glsl, EffectIface& out, std::string& stripped, std::string& error)
{
    out = EffectIface{};
    return effect_interface_impl(glsl, out, stripped, error, false);
}

bool effect_interface_vertex(const std::string& glsl, EffectIface& f, std::string& stripped, std::string& error)
{
    return effect_interface_impl(glsl, f, stripped, error, true);
}

static bool effect_interface_impl(const std::string& glsl, EffectIface& out, std::string& stripped,
                                  std::string& error, bool vertex)
{
    std::vector<Tk> tk = tokenize(glsl);
    const size_t    n  = tk.size();
    auto next_real = [&](size_t from) {
        while (from < n && (tk[from].kind == T::Space || tk[from].kind == T::Comment))
            ++from;
        return from;
    };
    auto blank = [&](size_t from, size_t to) {   // [from, to]: kept only as line breaks
        for (size_t k = from; k <= to && k < n; ++k)
        {
            std::string keep;
            for (char ch : tk[k].text)
                if (ch == '\n')
                    keep += '\n';
            tk[k].text = keep;
            tk[k].kind = T::Space;
        }
    };
    auto fail = [&](int line, const std::string& why) {
        error = "line " + std::to_string(line) + ": " + why;
        return false;
    };

    int  depth = 0;
    bool start = true;   // at depth 0, where a declaration may begin
    std::vector<bool> taken(16, false);
    // What the other stage laid out already: kept where it is.
    for (const EffectUniform& u : out.uniforms)
        for (int q = u.offset; q < u.offset + u.n && q < 16; ++q)
            taken[(size_t)q] = true;
    for (size_t i = 0; i < n; ++i)
    {
        const Tk& t = tk[i];
        if (t.kind == T::Space || t.kind == T::Comment || t.kind == T::Preproc)
            continue;
        if (t.kind == T::Ident && t.text.size() == 2 && t.text[0] == 'u' && t.text[1] >= '0' && t.text[1] <= '7')
            out.uses_u = true;
        if (t.kind == T::Punct)
        {
            if (t.text == "{") ++depth;
            else if (t.text == "}") --depth;
            start = depth == 0 && (t.text == ";" || t.text == "}");
            continue;
        }
        // `in` / `out` -- GLSL 3's spelling of the predeclared names: `in vec4
        // dil_Vertex;` in a vertex stage, `in vec2 dil_TexCoord0;` / `out vec4
        // fColor;` in a fragment one -- are taken out like `varying`.
        // Anything else is left for the parser's refusal (dilc review
        // 2026-10-19: a vertex `in dil_Vertex` met the fragment's message).
        if (depth == 0 && start && t.kind == T::Ident && (t.text == "in" || t.text == "out"))
        {
            size_t j = next_real(i + 1);
            if (j < n && (tk[j].text == "lowp" || tk[j].text == "mediump" || tk[j].text == "highp"))
                j = next_real(j + 1);
            const size_t nm   = j < n ? next_real(j + 1) : n;
            const size_t semi = nm < n ? next_real(nm + 1) : n;
            const bool   in_q = t.text == "in";
            bool         predeclared = false;
            if (nm < n && semi < n && tk[semi].text == ";")
            {
                const std::string& ty = tk[j].text;
                const std::string& nmv = tk[nm].text;
                if (vertex)
                    predeclared = (in_q && nmv == "dil_Vertex" && ty == "vec4") ||
                         (in_q && nmv == "dil_MultiTexCoord0" && ty == "vec2") ||
                         (!in_q && nmv == "dil_TexCoord0" && ty == "vec2");
                else
                    predeclared = (in_q && nmv == "dil_TexCoord0" && ty == "vec2") ||
                         (!in_q && nmv == "fColor" && ty == "vec4");
            }
            if (predeclared)
            {
                blank(i, semi);
                i     = semi;
                start = true;
                continue;
            }
        }
        if (depth != 0 || !start || t.kind != T::Ident ||
            (t.text != "uniform" && t.text != "varying" && t.text != "attribute"))
        {
            start = false;
            continue;
        }
        // `uniform [precision] type name ;`
        const bool    uniform = t.text == "uniform";
        size_t        j       = next_real(i + 1);
        if (j < n && (tk[j].text == "lowp" || tk[j].text == "mediump" || tk[j].text == "highp"))
            j = next_real(j + 1);
        const size_t  ty      = j;
        const size_t  nm      = ty < n ? next_real(ty + 1) : n;
        const size_t  semi    = nm < n ? next_real(nm + 1) : n;
        if (ty >= n || nm >= n || semi >= n || tk[nm].kind != T::Ident || tk[semi].text != ";")
            return fail(t.line, "declare one name a line, as `uniform float time;`");
        const std::string& type = tk[ty].text;
        const std::string& name = tk[nm].text;

        // Names which DIL predeclares: taken out, nothing to lay out.
        if ((name == "source" && type == "sampler2D") || (name == "dil_Opacity" && type == "float") ||
            name == "dil_TexCoord0" || (name == "dil_Matrix" && type == "mat4") || name == "dil_Vertex" ||
            name == "dil_MultiTexCoord0")
        {
            blank(i, semi);
            i = semi;
            start = true;
            continue;
        }
        if (!uniform)
            return fail(t.line, "`" + t.text + "` declares nothing of a ShaderEffect's own; dil_TexCoord0 is "
                                "predeclared");
        // The other stage's already: one uniform, of one type.
        bool known = false;
        for (const EffectUniform& u : out.uniforms)
            if (u.name == name)
            {
                const int k = type == "float" ? 1 : type == "vec2" ? 2 : type == "vec3" ? 3 : type == "vec4" ? 4 : 0;
                if (k != u.n)
                    return fail(t.line, "`" + name + "` is declared in both stages, as two types");
                known = true;
            }
        if (known)
        {
            blank(i, semi);
            i     = semi;
            start = true;
            continue;
        }
        if (type == "sampler2D" && vertex)
            return fail(t.line, "a ShaderEffect's vertex stage samples nothing");
        if (type == "sampler2D")
        {
            if (out.samplers.size() == 3)
                return fail(t.line, "a ShaderEffect samples at most three textures past `source`");
            EffectSampler s;
            s.name = name;
            s.slot = (int)out.samplers.size() + 1;
            s.line = t.line;
            out.samplers.push_back(s);
        }
        else
        {
            const int k = type == "float" ? 1 : type == "vec2" ? 2 : type == "vec3" ? 3 : type == "vec4" ? 4 : 0;
            if (!k)
                return fail(t.line, "a ShaderEffect's uniform is a float, vec2, vec3, vec4 or sampler2D, not " +
                                    type);
            const int align = k == 1 ? 1 : k == 2 ? 2 : 4;
            int at = -1;
            for (int o = 0; o + k <= 16 && at < 0; o += align)
            {
                bool free = true;
                for (int q = o; q < o + k; ++q)
                    free = free && !taken[(size_t)q];
                if (free)
                    at = o;
            }
            if (at < 0)
                return fail(t.line, "a ShaderEffect's numbers fit in 64 bytes (sixteen floats); `" + name +
                                    "` does not");
            for (int q = at; q < at + k; ++q)
                taken[(size_t)q] = true;
            EffectUniform u;
            u.name   = name;
            u.n      = k;
            u.offset = at;
            u.line   = t.line;
            out.uniforms.push_back(u);
        }
        blank(i, semi);
        i     = semi;
        start = true;
    }
    if (out.uses_u && !out.uniforms.empty())
        return fail(out.uniforms[0].line, "a ShaderEffect reads either u0..u7 or uniforms of its own, not both: "
                                          "they share the same 64 bytes");
    stripped.clear();
    for (const Tk& t : tk)
        stripped += t.text;
    return true;
}

// What effect_vertex_builtin_text() puts before the shader's own text. One
// constant, so effect_vertex_prefix_lines() cannot drift from it.
static const char* const kVertexBuiltinPrefix =
    "uniform mat4 dil_Matrix;\n"
    "uniform highp vec4 dil_u0;\n"
    "uniform highp vec4 dil_u1;\n"
    "uniform highp vec4 dil_u2;\n"
    "uniform highp vec4 dil_u3;\n"
    "uniform highp float dil_Opacity;\n"
    "layout(location = 0) in vec2 aPos;\n"
    "layout(location = 1) in vec2 aUV;\n"
    "layout(location = 2) in vec4 aCol;\n"
    "layout(location = 0) out highp vec2 dil_TexCoord0;\n"
    "layout(location = 1) out lowp vec4 dil_vCol;\n"
    "highp vec4 dil_Vertex;\n"
    "highp vec2 dil_MultiTexCoord0;\n";

int effect_vertex_prefix_lines(const EffectIface&)
{
    int n = 0;
    for (const char* c = kVertexBuiltinPrefix; *c; ++c)
        if (*c == '\n')
            ++n;
    return n;
}

std::string effect_vertex_builtin_text(const EffectIface& f, const std::string& stripped)
{
    // The shader's names onto the block, and main() renamed: the text is
    // rewritten token by token, so nothing else of it changes.
    std::vector<Tk> tk = tokenize(stripped);
    std::string     body;
    static const char* const kComp = "xyzw";
    bool after_dot = false;   // the previous real token is `.`: a swizzle, never a name
    for (const Tk& t : tk)
    {
        if (t.kind == T::Space || t.kind == T::Comment)
        {
            body += t.text;
            continue;
        }
        const bool sel = after_dot;
        after_dot      = t.kind == T::Punct && t.text == ".";
        if (t.kind != T::Ident || sel)
        {
            body += t.text;
            continue;
        }
        if (t.text == "main")
        {
            body += "dil_user_main";
            continue;
        }
        // The wrapper's own inputs: a shader's name spelled like one is its
        // own thing (the ShaderEffect front end knows nothing of aPos), so it
        // is moved out of the way (dilc review 2026-10-19).
        if (t.text == "aPos" || t.text == "aUV" || t.text == "aCol")
        {
            body += "dil_" + t.text;
            continue;
        }
        if (t.text.size() == 2 && t.text[0] == 'u' && t.text[1] >= '0' && t.text[1] <= '7')
        {
            const int i = t.text[1] - '0';
            body += "(dil_u" + std::to_string(i / 4) + "." + kComp[i % 4] + ")";
            continue;
        }
        bool done = false;
        for (const EffectUniform& u : f.uniforms)
            if (t.text == u.name)
            {
                body += "(dil_u" + std::to_string(u.offset / 4) + ".";
                for (int k = 0; k < u.n; ++k)
                    body += kComp[u.offset % 4 + k];
                body += ")";
                done = true;
                break;
            }
        if (!done)
            body += t.text;
    }
    return kVertexBuiltinPrefix +
           body +
           "\nvoid main()\n"
           "{\n"
           "    dil_Vertex = vec4(aPos, 0.0, 1.0);\n"
           "    dil_MultiTexCoord0 = aUV;\n"
           "    dil_vCol = aCol;\n"
           "    dil_user_main();\n"
           "}\n";
}

std::string effect_gl_text(const EffectIface& f, const std::string& stripped)
{
    if (f.uniforms.empty() && f.samplers.empty())
        return stripped;
    static const char* const kComp = "xyzw";
    std::string o;
    for (const EffectUniform& u : f.uniforms)
    {
        o += "#define " + u.name + " (uU[" + std::to_string(u.offset / 4) + "].";
        for (int k = 0; k < u.n; ++k)
            o += kComp[(u.offset % 4) + k];
        o += ")\n";
    }
    for (const EffectSampler& s : f.samplers)
        o += "#define " + s.name + " uTex" + std::to_string(s.slot) + "\n";
    return o + stripped;
}

ParseResult parse(const std::string& glsl, const Options& opt_in, bool vertex)
{
    ParseResult r;
    Options opt = opt_in;
    opt.vertex  = opt.vertex || (vertex && !opt.builtin);
    const std::vector<Tk> raw = tokenize(glsl);
    if (!check_subset(raw, opt, r.error))
        return r;
    r.shader.builtin = opt.builtin;
    r.shader.vertex  = vertex;
    try
    {
        Parser ps(opt, vertex, r.shader);
        ps.lex(raw);
        ps.parse_unit();
        r.vec_compares = std::move(ps.vec_cmps);
        r.facts        = std::move(ps.facts);
        r.wraps        = std::move(ps.wraps);
        r.do_loops     = std::move(ps.do_loops);
        r.ok = true;
    }
    catch (const Fail& f)
    {
        r.error = f.msg;
    }
    return r;
}

//-----------------------------------------------------------------------------
// GLSL re-emitted from the checked tree (dilc review pass 2, 2026-10-18)
//-----------------------------------------------------------------------------
//
// The GL backend used to compile the user's ORIGINAL text -- the one backend
// that did -- so every divergence between the subset's desktop-3.30 rules and
// a device's GLSL ES 3.00 compiler surfaced at app start. The writer below
// re-emits the checked tree as GLSL that is valid under BOTH `#version 300 es`
// and `#version 330 core`, to be wrapped by the same preludes the GL backend
// always used (dil/render/dil_gl.cpp's kCustomPrelude / kCustomVertexPrelude,
// and effect_gl_text()'s #defines for a shader's own uniforms and samplers):
//   * every implicit int -> float / int -> uint conversion is written out
//     (ES 3.00 has none; the tree holds them as Convert/Splat nodes);
//   * texture2D() was normalized to texture() at parse;
//   * a module-scope initialiser that is not a constant expression moves to
//     the top of main(), where the SPIR-V and MSL emitters already run it;
//   * a function that redefines a built-in (3.30 forbids redefining, ES 3.00
//     even overloading) is renamed dil_<name>, call sites with it -- a user
//     name cannot start with dil_ (declare()), so nothing collides;
//   * fma(), which neither ES 3.00 nor 3.30 core has, becomes (a * b + c).
// Comments and layout are dropped. The interface is written by the names the
// preludes DECLARE (dilc review 2026-10-19): dil_TexCoord0 is vUV, source is
// uTex, a shader's own sampler uTex<slot>, u0..u7 and its own uniforms
// uU[k].x..; fColor, gl_Position, dil_Matrix, dil_Vertex and dil_MultiTexCoord0
// are declared under their own names, and dil_Opacity (the runtime's #define)
// and main (#define'd to dil_user_main in a vertex stage) are kept. Nothing
// in the text depends on the preludes' other #defines -- they stay for a text
// dilc did not regenerate -- and a shader's own name that a prelude declares
// is written dil_<name>.

// GLSL's built-in function names a shader's own function may lawfully take in
// the subset (parse_call prefers the user function). These are renamed in the
// output; the list covers the ES 3.00 / 3.30 built-ins reachable as user
// function names (the vector-compare family, any/all and the texture* lookups
// are already refused as tokens).
bool is_builtin_function_name(const std::string& n)
{
    static const std::set<std::string> s = {
        "radians", "degrees", "sin", "cos", "tan", "asin", "acos", "atan", "sinh", "cosh", "tanh",
        "asinh", "acosh", "atanh", "pow", "exp", "log", "exp2", "log2", "sqrt", "inversesqrt",
        "abs", "sign", "floor", "trunc", "round", "roundEven", "ceil", "fract", "mod", "modf",
        "min", "max", "clamp", "mix", "step", "smoothstep", "isnan", "isinf",
        "floatBitsToInt", "floatBitsToUint", "intBitsToFloat", "uintBitsToFloat", "fma",
        "frexp", "ldexp", "packSnorm2x16", "packUnorm2x16", "unpackSnorm2x16", "unpackUnorm2x16",
        "packHalf2x16", "unpackHalf2x16", "length", "distance", "dot", "cross", "normalize",
        "faceforward", "reflect", "refract", "matrixCompMult", "outerProduct", "transpose",
        "determinant", "inverse", "dFdx", "dFdy", "fwidth",
    };
    return s.count(n) != 0;
}

namespace {

bool glsl_builtin_fn_name(const std::string& n) { return is_builtin_function_name(n); }

// The names dil/render/dil_gl.cpp's preludes declare around a ShaderEffect's
// text (kCustomPrelude, kCustomVertexPrelude): a shader's own variable or
// function of one of these names would redeclare or shadow it -- a local
// `vUV` made the later dil_TexCoord0 (written vUV) read the local (dilc review
// 2026-10-19) -- so the writer renames it.
bool gl_prelude_name(const std::string& n)
{
    static const std::set<std::string> s = {
        "uTex", "uTex1", "uTex2", "uTex3", "uU", "vUV", "vCol", "fColor", "aPos", "aUV", "aCol",
        "dil_Matrix", "dil_Vertex", "dil_MultiTexCoord0", "uP", "uP0", "uP1", "uP2", "uP3",
    };
    return s.count(n) != 0;
}

// The shortest float literal that reads back as the same 32-bit value, with a
// `.` or exponent so GLSL sees a float. GLSL has no NaN or infinity literal;
// those go through the bit-pattern built-ins ES 3.00 and 3.30 both have.
std::string gles_float_lit(double v)
{
    const float f = (float)v;
    if (std::isnan(f))
        return "uintBitsToFloat(0x7fc00000u)";
    if (std::isinf(f))
        return f < 0 ? "uintBitsToFloat(0xff800000u)" : "uintBitsToFloat(0x7f800000u)";
    char buf[48];
    for (int prec = 6; prec <= 9; ++prec)
    {
        snprintf(buf, sizeof(buf), "%.*g", prec, (double)f);
        if ((float)strtod(buf, nullptr) == f)
            break;
    }
    std::string s = buf;
    if (s.find_first_of(".e") == std::string::npos)
        s += ".0";
    return f < 0 || (f == 0 && std::signbit(f)) ? "(" + s + ")" : s;
}

struct GlesWriter
{
    const Shader& sh;

    std::map<const Func*, std::string> fnames;
    std::set<const Var*>               const_vars;   // emitted as compile-time const
    std::vector<std::string>           hoisted;      // module-scope initialisers moved into main()

    explicit GlesWriter(const Shader& s) : sh(s) {}

    //-- helpers (the same shapes as dil_msl.cpp's) ----------------------------

    // "(a + b)" -> "a + b", for a statement or a condition.
    static std::string strip(const std::string& s)
    {
        if (s.size() < 2 || s.front() != '(' || s.back() != ')')
            return s;
        int d = 0;
        for (size_t i = 0; i < s.size(); ++i)
        {
            if (s[i] == '(')
                ++d;
            else if (s[i] == ')' && --d == 0 && i + 1 != s.size())
                return s;
        }
        return s.substr(1, s.size() - 2);
    }

    // strip(), for where a comma means something else (an initialiser, an
    // argument, a subscript): kept whole when taking the parentheses off would
    // leave a comma at the top.
    static std::string strip_value(const std::string& s)
    {
        const std::string in = strip(s);
        if (in.size() == s.size())
            return s;
        int d = 0;
        for (const char ch : in)
        {
            if (ch == '(' || ch == '[')
                ++d;
            else if (ch == ')' || ch == ']')
                --d;
            else if (ch == ',' && d == 0)
                return s;
        }
        return in;
    }

    static std::string pad(int ind) { return std::string((size_t)ind * 4, ' '); }

    static std::string swz(const std::vector<int>& comps)
    {
        std::string s;
        for (int c : comps)
            s += "xyzw"[c];
        return s;
    }

    static std::string list(const std::vector<std::string>& a)
    {
        std::string s;
        for (size_t i = 0; i < a.size(); ++i)
            s += (i ? ", " : "") + a[i];
        return s;
    }

    // Whether `e` is a constant expression to GLSL ES 3.00 (literals, const
    // variables whose own initialisers were constant, and operators and
    // constructors over them). Built-in calls are counted out -- conservative,
    // and hoisting is always valid.
    bool const_expr(const Expr& e) const
    {
        switch (e.kind)
        {
        case Ek::Lit:
            return true;
        case Ek::Var:
            return const_vars.count(e.var) != 0;
        case Ek::Unary:
        case Ek::Binary:
        case Ek::Logic:
        case Ek::Cond:
        case Ek::Ctor:
        case Ek::Convert:
        case Ek::Splat:
        case Ek::Swizzle:
            break;
        default:
            return false;
        }
        for (const ExprP& a : e.args)
            if (a && !const_expr(*a))
                return false;
        return true;
    }

    // A name of the shader's own, as written: renamed when a GL prelude
    // declares it (gl_prelude_name).
    static std::string own(const std::string& n) { return gl_prelude_name(n) ? "dil_" + n : n; }

    std::string ref(const Var& v) const
    {
        // The interface by the names the preludes DECLARE (dilc review
        // 2026-10-19): the text no longer leans on their #defines, so a
        // shader's own uniform named `r` cannot rewrite `c.r`, and a local
        // named `vUV` cannot capture dil_TexCoord0. dil_Opacity stays the
        // prelude's: what it is worth on GL is the runtime's choice.
        switch (v.storage)
        {
        case Storage::EffectOpacity:
            return "dil_Opacity";
        case Storage::EffectU:
        {
            std::string s = "uU[" + std::to_string(v.index / 4) + "].";
            for (int k = 0; k < v.type.n; ++k)
                s += "xyzw"[v.index % 4 + k];
            return s;
        }
        case Storage::Input:
        case Storage::Output:
            return v.name == "dil_TexCoord0" ? std::string("vUV") : v.name;
        case Storage::Sampler:
            return v.binding == 0 ? std::string("uTex") : "uTex" + std::to_string(v.binding - 2);
        case Storage::Uniform:
            return v.name;
        default:
            return own(v.name);
        }
    }

    //-- expressions -----------------------------------------------------------

    std::string lit(const Expr& e) const
    {
        switch (e.type.base)
        {
        case Base::Float:
            return gles_float_lit(e.f);
        case Base::Int:
        {
            const long long v = (long long)(int32_t)e.i;
            if (v == -2147483648LL)
                return "(-2147483647 - 1)";
            return v < 0 ? "(" + std::to_string(v) + ")" : std::to_string(v);
        }
        case Base::UInt:
            return std::to_string((unsigned long long)(uint32_t)e.i) + "u";
        default:
            return e.i ? "true" : "false";
        }
    }

    std::string rv(const Expr& e)
    {
        switch (e.kind)
        {
        case Ek::Lit:
            return lit(e);
        case Ek::Var:
            return ref(*e.var);
        case Ek::Unary:
            return "(" + e.op + rv(*e.args[0]) + ")";
        case Ek::Binary:
            return "(" + rv(*e.args[0]) + " " + e.op + " " + rv(*e.args[1]) + ")";
        case Ek::Logic:
            return "(" + rv(*e.args[0]) + " " + e.op + " " + rv(*e.args[1]) + ")";
        case Ek::Assign:
            return "(" + rv(*e.args[0]) + " " + (e.op == "=" ? std::string("=") : e.op + "=") + " " +
                   rv(*e.args[1]) + ")";
        case Ek::Cond:
            return "(" + rv(*e.args[0]) + " ? " + rv(*e.args[1]) + " : " + rv(*e.args[2]) + ")";
        case Ek::IncDec:
            return e.prefix ? "(" + e.op + rv(*e.args[0]) + ")" : "(" + rv(*e.args[0]) + e.op + ")";
        case Ek::Comma:
            return "(" + rv(*e.args[0]) + ", " + rv(*e.args[1]) + ")";
        case Ek::Call:
        {
            std::vector<std::string> a;
            for (const ExprP& x : e.args)
                a.push_back(rv(*x));
            return fnames.at(e.fn) + "(" + list(a) + ")";
        }
        case Ek::Ctor:
        case Ek::Convert:
        case Ek::Splat:
        {
            // All three are GLSL constructors (they convert and widen
            // natively). An int literal under a float conversion reads better
            // as its float form: float(1) -> 1.0.
            // The literal's 32-bit value, as lit() writes it: `0xFFFFFFFF` is
            // the int -1, so float(0xFFFFFFFF) is -1.0, not 4.29e9 (dilc
            // review 2026-10-19).
            if (e.kind == Ek::Convert && e.type.base == Base::Float && e.type.n == 1 &&
                e.args[0]->kind == Ek::Lit &&
                (e.args[0]->type.base == Base::Int || e.args[0]->type.base == Base::UInt))
                return gles_float_lit(e.args[0]->type.base == Base::Int ? (double)(int32_t)e.args[0]->i
                                                                         : (double)(uint32_t)e.args[0]->i);
            std::vector<std::string> a;
            for (const ExprP& x : e.args)
                a.push_back(rv(*x));
            return e.type.name() + "(" + list(a) + ")";
        }
        case Ek::Builtin:
        {
            std::vector<std::string> a;
            for (const ExprP& x : e.args)
                a.push_back(rv(*x));
            if (e.name == "atan2")   // the tree's name for two-argument atan
                return "atan(" + list(a) + ")";
            if (e.name == "fma")     // neither ES 3.00 nor 3.30 core has fma()
                return "(" + a[0] + " * " + a[1] + " + " + a[2] + ")";
            return e.name + "(" + list(a) + ")";
        }
        case Ek::Swizzle:
            return rv(*e.args[0]) + "." + swz(e.comps);
        case Ek::Index:
            return rv(*e.args[0]) + "[" + strip_value(rv(*e.args[1])) + "]";
        case Ek::Texture:
            return "texture(" + ref(*e.var) + ", " + strip_value(rv(*e.args[0])) + ")";
        }
        fail(e.line, "internal: unhandled expression in the GLSL writer");
    }

    //-- statements ------------------------------------------------------------

    // `const` is kept only over a constant-expression initialiser: 3.30 core
    // and ES 3.00 both require one there. Dropping it changes nothing else --
    // writes were already refused at parse.
    std::string decl(const Var& v)
    {
        const bool keep_const = v.is_const && v.init && const_expr(*v.init);
        if (keep_const)
            const_vars.insert(&v);
        std::string s = (keep_const ? "const " : "") + v.type.name() + " " + own(v.name);
        if (v.init)
            s += " = " + strip_value(rv(*v.init));
        return s;
    }

    void body(const Stmt& s, int ind, std::string& o)
    {
        if (s.kind == Sk::Block)
        {
            stmt(s, ind, o);
            return;
        }
        o += pad(ind) + "{\n";
        stmt(s, ind + 1, o);
        o += pad(ind) + "}\n";
    }

    void stmt(const Stmt& s, int ind, std::string& o)
    {
        const std::string p = pad(ind);
        switch (s.kind)
        {
        case Sk::Empty:
            return;
        case Sk::Block:
            o += p + "{\n";
            for (const StmtP& c : s.body)
                stmt(*c, ind + 1, o);
            o += p + "}\n";
            return;
        case Sk::Decl:
            for (Var* v : s.vars)
                o += p + decl(*v) + ";\n";
            return;
        case Sk::Expr:
            o += p + strip(rv(*s.expr)) + ";\n";
            return;
        case Sk::If:
            o += p + "if (" + strip(rv(*s.expr)) + ")\n";
            body(*s.then_s, ind, o);
            if (s.else_s)
            {
                o += p + "else\n";
                body(*s.else_s, ind, o);
            }
            return;
        case Sk::For:
        {
            std::string init;
            if (s.init && s.init->kind == Sk::Decl)
            {
                for (size_t i = 0; i < s.init->vars.size(); ++i)
                {
                    const std::string d = decl(*s.init->vars[i]);
                    // `int i = 0, j = 1`: the type is written once.
                    const size_t skip = d.compare(0, 6, "const ") == 0 ? 6 : 0;
                    init += i == 0 ? d : ", " + d.substr(d.find(' ', skip) + 1);
                }
            }
            else if (s.init && s.init->kind == Sk::Expr)
                init = strip(rv(*s.init->expr));
            o += p + "for (" + init + "; " + (s.expr ? strip(rv(*s.expr)) : std::string()) + "; " +
                 (s.step ? strip(rv(*s.step)) : std::string()) + ")\n";
            body(*s.then_s, ind, o);
            return;
        }
        case Sk::While:
            o += p + "while (" + strip(rv(*s.expr)) + ")\n";
            body(*s.then_s, ind, o);
            return;
        case Sk::DoWhile:
            o += p + "do\n";
            body(*s.then_s, ind, o);
            o += p + "while (" + strip(rv(*s.expr)) + ");\n";
            return;
        case Sk::Return:
            o += p + (s.expr ? "return " + strip(rv(*s.expr)) + ";\n" : std::string("return;\n"));
            return;
        case Sk::Break:
            o += p + "break;\n";
            return;
        case Sk::Continue:
            o += p + "continue;\n";
            return;
        case Sk::Discard:
            o += p + "discard;\n";
            return;
        }
    }

    //-- functions -------------------------------------------------------------

    std::string signature(const Func& f)
    {
        std::vector<std::string> ps;
        for (const Var* v : f.params)
        {
            std::string s;
            if (v->dir == ParamDir::Out)
                s += "out ";
            else if (v->dir == ParamDir::InOut)
                s += "inout ";
            s += v->type.name();
            if (!v->name.empty())
                s += " " + own(v->name);
            ps.push_back(s);
        }
        return f.ret.name() + " " + fnames.at(&f) + "(" + list(ps) + ")";
    }

    std::string run()
    {
        for (const auto& f : sh.funcs)
            fnames[f.get()] = (f.get() != sh.main && (glsl_builtin_fn_name(f->name) || gl_prelude_name(f->name)))
                                  ? "dil_" + f->name
                                  : f->name;

        std::string o;

        // The shader's own module-scope variables, in declaration order. (The
        // interface and a shader's own uniforms are the preludes'; only
        // Storage::Global is the shader's to declare.)
        for (const Var* v : sh.globals)
        {
            if (v->storage != Storage::Global)
                continue;
            if (v->init && !const_expr(*v->init))
            {
                // ES 3.00 wants a constant expression here; run it at the top
                // of main() instead, as the SPIR-V and MSL emitters always did.
                o += v->type.name() + " " + own(v->name) + ";\n";
                hoisted.push_back(own(v->name) + " = " + strip_value(rv(*v->init)) + ";");
                continue;
            }
            o += decl(*v) + ";\n";
        }

        // Prototypes first: a global initialiser hoisted into main() may call
        // a function whose definition follows main's.
        for (const auto& f : sh.funcs)
            if (f.get() != sh.main)
                o += signature(*f) + ";\n";

        for (const auto& f : sh.funcs)
        {
            if (!f->defined)
                continue;   // a prototype that is never called is fine as is
            o += signature(*f) + "\n{\n";
            if (f.get() == sh.main)
                for (const std::string& h : hoisted)
                    o += "    " + h + "\n";
            for (const StmtP& c : f->body->body)
                stmt(*c, 1, o);
            o += "}\n";
        }
        return o;
    }
};

} // namespace

GlesResult glsl_to_gles(const std::string& glsl, const EffectIface* iface, bool vertex)
{
    // The shared front end first, so the GL path refuses exactly what the
    // translators refuse; then the writer above re-emits the checked tree.
    GlesResult r;
    Options    o;
    o.iface = iface;
    ParseResult checked = parse(glsl, o, vertex);
    if (!checked.ok)
    {
        r.error = checked.error;
        return r;
    }
    try
    {
        GlesWriter w(checked.shader);
        r.source = w.run();
        r.ok     = true;
    }
    catch (const Fail& f)
    {
        r.error = f.msg;
        return r;
    }
    // Debug hook: with DILC_GLES_DUMP=<dir> in the environment, every
    // re-emitted shader is also written there, so a build's GL texts can be
    // inspected without a flag of dilc's own.
#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable : 4996)
#endif
    const char* dir = getenv("DILC_GLES_DUMP");
#ifdef _MSC_VER
#pragma warning(pop)
#endif
    if (dir)
    {
        static int serial = 0;
        std::ofstream f(std::string(dir) + "/gles_" + std::to_string(++serial) + (vertex ? ".vert" : ".frag"),
                        std::ios::binary);
        f << r.source;
    }
    return r;
}

} // namespace glsl
} // namespace dilc
