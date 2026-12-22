#include "dil_msl.h"

#include "dil_glsl_subset.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <set>
#include <stdexcept>

// MSL from the checked GLSL front end, as dil_spirv.cpp builds SPIR-V from it:
// every conversion and widening is already a node in the tree, so each node is
// written out as one MSL expression, fully parenthesised.
//
// The shape of the output:
//   * MSL has no mutable program-scope variables, so what GLSL keeps at module
//     scope -- the inputs, the outputs and the shader's own globals -- is one
//     `Private` struct, made by the entry point and passed by reference (P) to
//     every function, with the uniform struct (U) and each texture + sampler.
//     A name the shader declares at module scope reads as `P.name`.
//   * the entry point copies the stage inputs into P, calls dil_run() (which
//     zeroes the outputs, initialises the globals in order and calls the
//     shader's main()), and returns the outputs;
//   * `out` and `inout` parameters are `thread T&`. GLSL copies them in and out,
//     so an argument that is a swizzle, a module-scope variable (the callee can
//     see it through P) or passed twice goes through a temporary declared at the
//     top of the caller: `(dil_t0 = v.xy, f(dil_t0), v.xy = dil_t0)`;
//   * every name the shader chose is kept unless MSL or C++ reserves it, it
//     shadows another one in the same function (GLSL's and C++'s scopes start
//     at different points), or it starts with dil_ -- then it gets a suffix.
//     Each overload of a function gets a name of its own.

namespace dilc {

namespace {

using namespace glsl;

struct Failure
{
    std::string msg;
};

[[noreturn]] void bail(int line, const std::string& what)
{
    throw Failure{ "line " + std::to_string(line) + ": " + what };
}

// Words C++ and MSL reserve, MSL's type names, and the metal:: functions a
// shader's own name would hide or collide with.
const std::set<std::string>& reserved()
{
    static const std::set<std::string> s = {
        // C++
        "alignas", "alignof", "and", "and_eq", "asm", "auto", "bitand", "bitor", "break", "case", "catch", "char",
        "char16_t", "char32_t", "class", "compl", "const", "constexpr", "const_cast", "continue", "decltype",
        "default", "delete", "do", "double", "dynamic_cast", "else", "enum", "explicit", "export", "extern",
        "false", "float", "for", "friend", "goto", "if", "inline", "int", "long", "mutable", "namespace", "new",
        "noexcept", "not", "not_eq", "nullptr", "operator", "or", "or_eq", "private", "protected", "public",
        "register", "reinterpret_cast", "return", "short", "signed", "sizeof", "static", "static_assert",
        "static_cast", "struct", "switch", "template", "this", "thread_local", "throw", "true", "try", "typedef",
        "typeid", "typename", "union", "unsigned", "using", "virtual", "void", "volatile", "wchar_t", "while",
        "xor", "xor_eq", "main", "std", "size_t", "ptrdiff_t", "NULL", "assert",
        // MSL
        "kernel", "vertex", "fragment", "compute", "device", "constant", "thread", "threadgroup",
        "threadgroup_imageblock", "ray_data", "object_data", "visible", "stitchable", "metal", "half", "bfloat",
        "uchar", "ushort", "uint", "ulong", "bool", "size_t", "texture1d", "texture1d_array", "texture2d",
        "texture2d_array", "texture2d_ms", "texture3d", "texturecube", "texturecube_array", "depth2d",
        "depth2d_array", "depthcube", "sampler", "array", "array_ref", "vec", "matrix", "packed_vec", "uniform",
        "atomic", "access", "coord", "filter", "address", "mip_filter", "compare_func", "level", "bias",
        "gradient2d", "min_lod_clamp", "imageblock", "visible_function_table", "intersection_function_table",
        "acceleration_structure", "patch_control_point", "render_grid", "mesh", "object", "INFINITY", "NAN",
        "MAXFLOAT", "HUGE_VALF", "M_PI_F", "FLT_MAX", "FLT_MIN", "FLT_EPSILON",
        // metal:: functions (beyond GLSL's own names)
        "saturate", "fmod", "fmin", "fmax", "fmin3", "fmax3", "fmedian3", "min3", "max3", "median3", "fabs",
        "rsqrt", "atan2", "dfdx", "dfdy", "fwidth", "select", "all", "any", "sincos", "powr", "exp10", "log10",
        "copysign", "fdim", "frexp", "ldexp", "ilogb", "modf", "nextafter", "rint", "mad", "clz", "ctz",
        "popcount", "rotate", "extract_bits", "insert_bits", "reverse_bits", "absdiff", "addsat", "subsat",
        "hadd", "rhadd", "mulhi", "madhi", "madsat", "mul24", "mad24", "as_type", "discard_fragment",
        "distance_squared", "length_squared", "determinant", "transpose", "isordered", "isunordered",
        "isfinite", "isnormal", "signbit", "sinpi", "cospi", "tanpi", "asinpi", "acospi", "atanpi", "atan2pi",
        "asinh", "acosh", "atanh", "cbrt", "nan", "precise", "fast", "abs", "threadgroup_barrier", "simd_sum",
        "quad_sum", "sample", "read", "write", "gather", "get_width", "get_height", "pack_float_to_unorm4x8",
        // what the emitter itself declares
        "P", "U", "in", "DilEffectIn", "DilEffectU", "DilPrivate", "In", "Out", "Uniforms", "Private",
        "position", "source_smp",
    };
    return s;
}

// GLSL's `gl_` is reserved there too; a shader cannot use it, but gl_Position
// is ours.
bool clashes(const std::string& n)
{
    if (reserved().count(n) != 0 || n.compare(0, 4, "dil_") == 0 || n.compare(0, 7, "packed_") == 0)
        return true;
    // MSL's sized types: float2, half4, int3, ushort2, float4x4, ...
    static const char* const scalars[] = { "float", "half", "bfloat", "int", "uint", "bool", "short", "ushort",
                                           "char", "uchar", "long", "ulong" };
    for (const char* sc : scalars)
    {
        const size_t k = strlen(sc);
        if (n.compare(0, k, sc) != 0 || n.size() <= k)
            continue;
        const std::string rest = n.substr(k);
        if ((rest.size() == 1 && rest[0] >= '1' && rest[0] <= '4') ||
            (rest.size() == 3 && rest[0] >= '1' && rest[0] <= '4' && rest[1] == 'x' && rest[2] >= '1' && rest[2] <= '4'))
            return true;
    }
    return false;
}

// A name for `want` that is not reserved and not in `taken` (which gets it).
std::string take(const std::string& want, std::set<std::string>& taken)
{
    std::string base = want.empty() ? std::string("p") : want;
    if (clashes(base))
        base += "_";
    std::string n = base;
    for (int k = 1; taken.count(n); ++k)
        n = base + std::to_string(k);
    taken.insert(n);
    return n;
}

std::string type_name(const Type& t)
{
    if (t.mat4)
        return "float4x4";
    const char* b = "void";
    switch (t.base)
    {
    case Base::Bool:  b = "bool"; break;
    case Base::Int:   b = "int"; break;
    case Base::UInt:  b = "uint"; break;
    case Base::Float: b = "float"; break;
    default:          break;
    }
    return t.n == 1 ? std::string(b) : b + std::to_string(t.n);
}

std::string float_lit(double v);

// `t` with every component zero.
std::string zero(const Type& t)
{
    const char* z = t.base == Base::Float ? "0.0" : t.base == Base::UInt ? "0u" : t.base == Base::Bool ? "false" : "0";
    return t.mat4 || t.n > 1 ? type_name(t) + "(" + z + ")" : std::string(z);
}

std::string float_lit(double v)
{
    const float f = (float)v;
    if (std::isnan(f))
        return "NAN";
    if (std::isinf(f))
        return f < 0 ? "(-INFINITY)" : "INFINITY";
    // The shortest form that reads back as the same float.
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

// "(a + b)" -> "a + b", for a statement or a condition.
std::string strip(const std::string& s)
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

// strip(), for where a comma means something else -- an initialiser (`float r =
// a, b` declares b), a value assigned in a statement, an argument, a
// subscript: kept whole when taking the parentheses off would leave a comma
// at the top. A call with `out` arguments is such a sequence (call()).
std::string strip_value(const std::string& s)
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

const char kPrelude[] =
    "#include <metal_stdlib>\n"
    "using namespace metal;\n"
    "#ifndef DIL_MSL_PRELUDE\n"
    "#define DIL_MSL_PRELUDE\n"
    "// GLSL's mod is x - y * floor(x / y); MSL's fmod truncates instead. Overloads,\n"
    "// not a template, so a literal argument converts.\n"
    "inline float  dil_mod(float x, float y)   { return x - y * floor(x / y); }\n"
    "inline float2 dil_mod(float2 x, float2 y) { return x - y * floor(x / y); }\n"
    "inline float3 dil_mod(float3 x, float3 y) { return x - y * floor(x / y); }\n"
    "inline float4 dil_mod(float4 x, float4 y) { return x - y * floor(x / y); }\n"
    "// sign() of an int (MSL's sign takes floats).\n"
    "inline int  dil_isign(int x)  { return int(x > 0) - int(x < 0); }\n"
    "inline int2 dil_isign(int2 x) { return int2(x > 0) - int2(x < 0); }\n"
    "inline int3 dil_isign(int3 x) { return int3(x > 0) - int3(x < 0); }\n"
    "inline int4 dil_isign(int4 x) { return int4(x > 0) - int4(x < 0); }\n"
    "// faceforward() of a float (MSL's takes vectors).\n"
    "inline float dil_faceforward(float n, float i, float nref) { return i * nref < 0.0 ? n : -n; }\n"
    "// normalize() of a float (MSL's takes vectors).\n"
    "inline float dil_normalize(float x) { return x / abs(x); }\n"
    "#endif\n";

struct Gen
{
    Shader&     sh;
    bool        effect;   // the ShaderEffect interface (not a built-in's)
    MslStage    stage;
    std::string entry;    // the entry point's name
    std::string ns;       // the namespace around everything but the entry ("" for none)

    // Type names.
    std::string t_in, t_out, t_u, t_p;

    std::map<const Var*, std::string>  names;    // the bare name: a local's, a member's, a sampler's
    std::map<const Func*, std::string> fnames;
    std::set<std::string>              fn_taken;   // every name a function body must not take
    std::vector<std::string>           env_decl, env_args;

    std::vector<MslUniform> uniforms;
    uint32_t                usize = 0;
    std::vector<Var*>       loose;   // the loose uniforms, in order
    std::vector<Var*>       samplers;

    // The function being written.
    std::vector<std::string> temps;
    int                      temp_serial = 0;

    Gen(Shader& s, bool eff, MslStage st, const std::string& e, const std::string& n)
        : sh(s), effect(eff), stage(st), entry(e), ns(n)
    {
    }

    std::string qual(const std::string& t) const { return ns.empty() ? t : ns + "::" + t; }

    //-- names ---------------------------------------------------------------

    std::string ref(const Var& v)
    {
        switch (v.storage)
        {
        case Storage::Local:
        case Storage::Param:
            return names.at(&v);
        case Storage::Global:
        case Storage::Input:
        case Storage::Output:
            return "P." + names.at(&v);
        case Storage::Uniform:
            // A vec3 is a packed_float3 in the struct (std140's place for it).
            if (!v.type.mat4 && v.type.n == 3)
                return type_name(v.type) + "(U." + names.at(&v) + ")";
            return "U." + names.at(&v);
        case Storage::EffectU:
        {
            // n floats of one vec4 of the block, from the offset.
            std::string s = "U.u[" + std::to_string(v.index / 4) + "].";
            for (int k = 0; k < v.type.n; ++k)
                s += "xyzw"[v.index % 4 + k];
            return s;
        }
        case Storage::EffectOpacity:
            return "U.dil_Opacity";
        case Storage::Sampler:
            break;
        }
        bail(v.line, "internal: `" + v.name + "` used as a value");
    }

    //-- expressions ---------------------------------------------------------

    static std::string swz(const std::vector<int>& comps)
    {
        std::string s;
        for (int c : comps)
            s += "xyzw"[c];
        return s;
    }

    std::string list(const std::vector<std::string>& a)
    {
        std::string s;
        for (size_t i = 0; i < a.size(); ++i)
            s += (i ? ", " : "") + a[i];
        return s;
    }

    std::string builtin(const Expr& e)
    {
        const std::string& nm = e.name;
        // modf(x, out i): metal::modf takes a `thread T&`, which a swizzle or
        // a vector component cannot bind to -- through a temporary, as call()
        // passes an `out` argument (dilc review 2026-10-19).
        if (nm == "modf")
        {
            const std::string x  = rv(*e.args[0]);
            const std::string lv = rv(*e.args[1]);
            const std::string t  = temp(e.type, "t");
            const std::string r  = temp(e.type, "r");
            return "(" + r + " = modf(" + strip_value(x) + ", " + t + "), " + lv + " = " + t + ", " + r + ")";
        }
        std::vector<std::string> a;
        for (const ExprP& x : e.args)
            a.push_back(rv(*x));
        const Type&        at = e.args[0]->type;
        static const std::map<std::string, std::string> renamed = {
            { "inversesqrt", "rsqrt" }, { "dFdx", "dfdx" }, { "dFdy", "dfdy" }, { "mod", "dil_mod" },
            // dilc review 2026-10-19
            { "roundEven", "rint" },
        };
        auto r = renamed.find(nm);
        if (r != renamed.end())
            return r->second + "(" + list(a) + ")";
        // The bit casts.
        if (nm == "floatBitsToInt" || nm == "floatBitsToUint" || nm == "intBitsToFloat" || nm == "uintBitsToFloat")
            return "as_type<" + type_name(e.type) + ">(" + strip_value(a[0]) + ")";
        // normalize() of a float (MSL's takes vectors): x / |x|, as GLSL's.
        if (nm == "normalize" && at.n == 1)
            return "dil_normalize(" + a[0] + ")";
        if (nm == "radians")
            return "(" + a[0] + " * 0.0174532925)";
        if (nm == "degrees")
            return "(" + a[0] + " * 57.2957795)";
        if (nm == "sign" && at.base != Base::Float)
            return "dil_isign(" + a[0] + ")";
        if (at.n == 1)
        {
            // MSL's geometric functions take vectors.
            if (nm == "length")
                return "abs(" + a[0] + ")";
            if (nm == "distance")
                return "abs(" + a[0] + " - " + a[1] + ")";
            if (nm == "dot")
                return "(" + a[0] + " * " + a[1] + ")";
            if (nm == "faceforward")
                return "dil_faceforward(" + list(a) + ")";
        }
        return nm + "(" + list(a) + ")";
    }

    std::string ctor(const Expr& e)
    {
        const Type&       t  = e.type;
        const std::string tn = type_name(t);
        if (t.is_scalar())
            return tn + "(" + rv(*e.args[0]) + ")";
        if (e.args.size() == 1)
        {
            const Expr& a = *e.args[0];
            std::string s = rv(a);
            if (a.type.n > t.n)   // vec3(v4): the first components
                s += "." + std::string("xyzw").substr(0, (size_t)t.n);
            else if (a.type.n == 1 && a.type.base != t.base)
                s = type_name(a.type.with_base(t.base)) + "(" + s + ")";
            return tn + "(" + s + ")";
        }
        std::vector<std::string> parts;
        for (const ExprP& a : e.args)
        {
            std::string s = rv(*a);
            if (a->type.base != t.base)
                s = type_name(a->type.with_base(t.base)) + "(" + s + ")";
            parts.push_back(s);
        }
        return tn + "(" + list(parts) + ")";
    }

    std::string temp(const Type& t, const char* kind)
    {
        const std::string n = std::string("dil_") + kind + std::to_string(temp_serial++);
        temps.push_back(type_name(t) + " " + n + ";");
        return n;
    }

    std::string call(const Expr& e)
    {
        Func&                    f = *e.fn;
        std::vector<std::string> args, before, after;
        for (size_t i = 0; i < e.args.size(); ++i)
        {
            const Var&  pv = *f.params[i];
            const Expr& a  = *e.args[i];
            if (pv.dir == ParamDir::In)
            {
                args.push_back(rv(a));
                continue;
            }
            // A local or a parameter, passed once, can be the reference itself:
            // nothing else can see it while the callee runs.
            bool direct = a.kind == Ek::Var &&
                          (a.var->storage == Storage::Local || a.var->storage == Storage::Param);
            for (size_t j = 0; direct && j < e.args.size(); ++j)
                if (j != i && f.params[j]->dir != ParamDir::In && e.args[j]->kind == Ek::Var &&
                    e.args[j]->var == a.var)
                    direct = false;
            const std::string lv = rv(a);
            if (direct)
            {
                args.push_back(lv);
                continue;
            }
            const std::string t = temp(pv.type, "t");
            if (pv.dir == ParamDir::InOut)
                before.push_back(t + " = " + lv);
            after.push_back(lv + " = " + t);
            args.push_back(t);
        }
        std::vector<std::string> env = args;
        env.insert(env.end(), env_args.begin(), env_args.end());
        std::string c = fnames.at(&f) + "(" + list(env) + ")";
        if (after.empty())
            return c;
        std::vector<std::string> seq = before;
        std::string              result;
        if (!f.ret.is_void())
        {
            result = temp(f.ret, "r");
            c      = result + " = " + c;
        }
        seq.push_back(c);
        seq.insert(seq.end(), after.begin(), after.end());
        if (!result.empty())
            seq.push_back(result);
        return "(" + list(seq) + ")";
    }

    std::string rv(const Expr& e)
    {
        switch (e.kind)
        {
        case Ek::Lit:
            switch (e.type.base)
            {
            case Base::Float: return float_lit(e.f);
            case Base::Int:
            {
                const long long v = (int32_t)e.i;
                if (v == -2147483648LL)
                    return "(-2147483647 - 1)";
                return v < 0 ? "(" + std::to_string(v) + ")" : std::to_string(v);
            }
            case Base::UInt:  return std::to_string((unsigned long long)(uint32_t)e.i) + "u";
            default:          return e.i ? "true" : "false";
            }
        case Ek::Var:
            return ref(*e.var);
        case Ek::Unary:
            return "(" + e.op + rv(*e.args[0]) + ")";
        case Ek::Binary:
        {
            const std::string a = rv(*e.args[0]), b = rv(*e.args[1]);
            // GLSL compares whole vectors; MSL compares per component.
            if (e.args[0]->type.is_vector() && (e.op == "==" || e.op == "!="))
                return std::string(e.op == "==" ? "all(" : "any(") + a + " " + e.op + " " + b + ")";
            return "(" + a + " " + e.op + " " + b + ")";
        }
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
            return call(e);
        case Ek::Ctor:
            return ctor(e);
        case Ek::Builtin:
            return builtin(e);
        case Ek::Convert:
        case Ek::Splat:
            return type_name(e.type) + "(" + rv(*e.args[0]) + ")";
        case Ek::Swizzle:
        {
            // v.zyx.x is v.x: one swizzle, which MSL can also assign through.
            std::vector<int> comps = e.comps;
            const Expr*      base  = e.args[0].get();
            while (base->kind == Ek::Swizzle)
            {
                for (int& c : comps)
                    c = base->comps[(size_t)c];
                base = base->args[0].get();
            }
            const std::string b = rv(*base);
            if (base->type.n == 1)   // a scalar's .x / .xx
                return comps.size() == 1 ? b : type_name(e.type) + "(" + b + ")";
            return b + "." + swz(comps);
        }
        case Ek::Index:
            return rv(*e.args[0]) + "[" + strip_value(rv(*e.args[1])) + "]";
        case Ek::Texture:
        {
            const std::string& t = names.at(e.var);
            // Explicit LOD 0, as the HLSL and SPIR-V emitters read it (dil_msl.h).
            return t + ".sample(" + t + "_smp, " + strip_value(rv(*e.args[0])) + ", level(0.0))";
        }
        }
        bail(e.line, "internal: unhandled expression");
    }

    //-- statements ----------------------------------------------------------

    static std::string pad(int ind) { return std::string((size_t)ind * 4, ' '); }

    std::string decl(const Var& v)
    {
        std::string s = (v.is_const ? "const " : "") + type_name(v.type) + " " + names.at(&v);
        if (v.init)
        {
            s += " = " + strip_value(rv(*v.init));
        }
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
                    init += i == 0 ? d : ", " + d.substr(d.find(' ', s.init->vars[i]->is_const ? 6 : 0) + 1);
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
            if (stage != MslStage::Fragment)
                bail(s.line, "`discard` is for fragment shaders");
            o += p + "discard_fragment();\n";
            return;
        }
    }

    //-- functions -----------------------------------------------------------

    std::string signature(const Func& f)
    {
        std::vector<std::string> ps;
        for (const Var* v : f.params)
        {
            const std::string t = type_name(v->type);
            const std::string n = v->name.empty() ? std::string() : " " + names.at(v);
            ps.push_back(v->dir == ParamDir::In ? t + n : "thread " + t + "&" + n);
        }
        ps.insert(ps.end(), env_decl.begin(), env_decl.end());
        return type_name(f.ret) + " " + fnames.at(&f) + "(" + list(ps) + ")";
    }

    // The function's text, with the temporaries its calls needed at the top.
    std::string function(const std::string& sig, const std::string& inner)
    {
        std::string o = sig + "\n{\n";
        for (const std::string& t : temps)
            o += "    " + t + "\n";
        o += inner + "}\n";
        temps.clear();
        return o;
    }

    //-- the library ---------------------------------------------------------

    static uint32_t align_up(uint32_t v, uint32_t a) { return (v + a - 1) / a * a; }

    void name_everything()
    {
        std::set<std::string> members, umembers;
        for (Var* v : sh.globals)
        {
            switch (v->storage)
            {
            case Storage::Global:
            case Storage::Input:
            case Storage::Output:
                names[v] = take(v->name, members);
                break;
            case Storage::Uniform:
                if (v->type.base == Base::Bool)
                    bail(v->line, "a `uniform` cannot be a bool");
                names[v] = take(v->name, umembers);
                loose.push_back(v);
                break;
            case Storage::Sampler:
                samplers.push_back(v);
                break;
            default:
                break;
            }
        }

        // What every function receives after its own parameters.
        std::set<std::string> env;
        env_decl.push_back("thread " + t_p + "& P");
        env_args.push_back("P");
        if (effect || !loose.empty())
        {
            env_decl.push_back("constant " + t_u + "& U");
            env_args.push_back("U");
        }
        for (Var* v : samplers)
        {
            // The effect's `source` keeps its name (the entry point's parameter);
            // a built-in's sampler gets one whose _smp is free too.
            std::string n = "source";
            if (effect && v->binding == 0)
                env.insert(n);
            else
            {
                n = take(v->name, env);
                while (env.count(n + "_smp") || clashes(n + "_smp"))
                    n = take(v->name, env);
            }
            env.insert(n + "_smp");
            names[v] = n;
            env_decl.push_back("texture2d<float> " + n);
            env_decl.push_back("sampler " + n + "_smp");
            env_args.push_back(n);
            env_args.push_back(n + "_smp");
        }
        fn_taken = env;
        fn_taken.insert("dil_run");
        for (auto& f : sh.funcs)
            fnames[f.get()] = f.get() == sh.main ? std::string("dil_shader_main") : take(f->name, fn_taken);

        // Locals and parameters: unique within their function, and never one
        // of the names above.
        for (auto& f : sh.funcs)
        {
            std::set<std::string> taken = fn_taken;
            for (Var* v : f->params)
                if (!v->name.empty())
                    names[v] = take(v->name, taken);
            for (Var* v : f->locals)
                names[v] = take(v->name, taken);
        }
    }

    std::string uniform_struct()
    {
        std::string o = "struct " + t_u + "\n{\n";
        if (effect)
        {
            usize = 80;
            return o + "    float4 u[4];          // u0..u7, or the shader's own\n    float  dil_Opacity;\n};\n";
        }
        // std140's offsets, written out: Metal's own alignment of each member
        // divides the offset std140 gives it, so no implicit padding appears.
        uint32_t off = 0;
        int      pads = 0;
        auto pad_to = [&](uint32_t to) {
            if (to > off)
                o += "    float dil_pad" + std::to_string(pads++) + "[" + std::to_string((to - off) / 4) + "];\n";
            off = to;
        };
        for (Var* v : loose)
        {
            const Type& t = v->type;
            uint32_t    al = 4, size = 4;
            std::string tn = type_name(t);
            if (t.mat4) { al = 16; size = 64; }
            else if (t.n == 2) { al = 8; size = 8; }
            else if (t.n == 3) { al = 16; size = 12; tn = "packed_" + tn; }
            else if (t.n == 4) { al = 16; size = 16; }
            pad_to(align_up(off, al));
            o += "    " + tn + " " + names.at(v) + ";   // offset " + std::to_string(off) + "\n";
            uniforms.push_back({ v->name, off, size });
            off += size;
        }
        usize = align_up(off, 16);
        pad_to(usize);
        return o + "};\n";
    }

    static std::string flat(const Type& t) { return t.base == Base::Float ? "" : " [[flat]]"; }

    std::string run(std::string& error)
    {
        try
        {
            t_in  = effect ? "DilEffectIn" : "In";
            t_out = "Out";
            t_u   = effect ? "DilEffectU" : "Uniforms";
            t_p   = effect ? "DilPrivate" : "Private";
            name_everything();

            std::vector<Var*> ins, outs, globals;
            for (Var* v : sh.globals)
            {
                if (v->storage == Storage::Input)
                    ins.push_back(v);
                else if (v->storage == Storage::Output)
                    outs.push_back(v);
                else if (v->storage == Storage::Global)
                    globals.push_back(v);
            }
            const bool vertex = stage == MslStage::Vertex;
            // A fragment shader with one output returns it; otherwise an Out struct.
            const bool out_struct = vertex || outs.size() != 1;

            std::string o = kPrelude;
            o += "\n";
            if (!ns.empty())
                o += "namespace " + ns + " {\n\n";

            // The stage interface.
            if (effect)
                o += "struct DilEffectIn\n{\n    float4 position [[position]];\n"
                     "    float2 dil_TexCoord0 [[user(locn0)]];\n};\n";
            else if (!ins.empty())
            {
                o += "struct In\n{\n";
                for (Var* v : ins)
                    o += "    " + type_name(v->type) + " " + names.at(v) +
                         (vertex ? " [[attribute(" + std::to_string(v->location) + ")]]"
                                 : " [[user(locn" + std::to_string(v->location) + ")]]" + flat(v->type)) +
                         ";\n";
                o += "};\n";
            }
            if (out_struct)
            {
                o += "struct Out\n{\n";
                for (Var* v : outs)
                {
                    std::string at;
                    if (v->position)
                        at = " [[position]]";
                    else if (vertex)
                        // Interpolation qualifiers belong on the FRAGMENT's
                        // stage_in (the In struct above), not a vertex output
                        // (dilc review 2026-10-18).
                        at = " [[user(locn" + std::to_string(v->location) + ")]]";
                    else
                        at = " [[color(" + std::to_string(v->location) + ")]]";
                    o += "    " + type_name(v->type) + " " + names.at(v) + at + ";\n";
                }
                o += "};\n";
            }
            if (effect || !loose.empty())
                o += uniform_struct();

            // What GLSL keeps at module scope.
            o += "struct " + t_p + "\n{\n";
            for (Var* v : ins)
                o += "    " + type_name(v->type) + " " + names.at(v) + ";\n";
            for (Var* v : outs)
                o += "    " + type_name(v->type) + " " + names.at(v) + ";\n";
            for (Var* v : globals)
                o += "    " + type_name(v->type) + " " + names.at(v) + ";\n";
            if (ins.empty() && outs.empty() && globals.empty())
                o += "    int dil_unused;\n";
            o += "};\n\n";

            // The shader's functions, declared first: GLSL may call a function
            // whose prototype came before its body.
            for (auto& f : sh.funcs)
                if (f->defined)
                    o += signature(*f) + ";\n";
            o += "\n";
            for (auto& f : sh.funcs)
            {
                // A prototype nothing calls (the front end refuses a call of
                // one that is never defined): nothing to write.
                if (!f->defined)
                    continue;
                std::string inner;
                for (const StmtP& c : f->body->body)
                    stmt(*c, 1, inner);
                o += function(signature(*f), inner) + "\n";
            }

            // dil_run: the outputs zeroed, the globals initialised, main().
            {
                std::string inner;
                for (Var* v : outs)
                    inner += "    P." + names.at(v) + " = " + zero(v->type) + ";\n";
                for (Var* v : globals)
                    if (v->init)
                    {
                        inner += "    P." + names.at(v) + " = " + strip_value(rv(*v->init)) + ";\n";
                    }
                inner += "    dil_shader_main(" + list(env_args) + ");\n";
                o += function("void dil_run(" + list(env_decl) + ")", inner);
            }
            if (!ns.empty())
                o += "\n} // namespace " + ns + "\n";

            // The entry point.
            std::vector<std::string> ps;
            if (effect || !ins.empty())
                ps.push_back(qual(t_in) + " in [[stage_in]]");
            if (effect)
            {
                ps.push_back("texture2d<float> source [[texture(0)]]");
                ps.push_back("sampler source_smp [[sampler(0)]]");
                ps.push_back("constant " + qual(t_u) + "& U [[buffer(0)]]");
                // The shader's own samplers: slot k at 2 + k, as Vulkan's bindings.
                for (Var* v : samplers)
                    if (v->binding != 0)
                    {
                        const std::string b = std::to_string(v->binding);
                        ps.push_back("texture2d<float> " + names.at(v) + " [[texture(" + b + ")]]");
                        ps.push_back("sampler " + names.at(v) + "_smp [[sampler(" + b + ")]]");
                    }
            }
            else
            {
                if (!loose.empty())
                    ps.push_back("constant " + qual(t_u) + "& U [[buffer(" + (vertex ? "1" : "0") + ")]]");
                for (Var* v : samplers)
                {
                    const std::string b = std::to_string(v->binding);
                    ps.push_back("texture2d<float> " + names.at(v) + " [[texture(" + b + ")]]");
                    ps.push_back("sampler " + names.at(v) + "_smp [[sampler(" + b + ")]]");
                }
            }
            const std::string ret = out_struct ? qual(t_out) : type_name(outs[0]->type);
            o += "\n" + std::string(vertex ? "vertex " : "fragment ") + ret + " " + entry + "(" + list(ps) + ")\n{\n";
            o += "    " + qual(t_p) + " P;\n";
            for (Var* v : ins)
                o += "    P." + names.at(v) + " = in." + names.at(v) + ";\n";
            o += "    " + qual("dil_run") + "(" + list(env_args) + ");\n";
            if (out_struct)
            {
                o += "    " + qual(t_out) + " dil_out;\n";
                for (Var* v : outs)
                    o += "    dil_out." + names.at(v) + " = P." + names.at(v) + ";\n";
                o += "    return dil_out;\n";
            }
            else
                o += "    return P." + names.at(outs[0]) + ";\n";
            o += "}\n";
            return o;
        }
        catch (const Failure& f)
        {
            error = f.msg;
            return std::string();
        }
        catch (const std::exception& x)
        {
            // An emitter bug is an error, never a crash (dilc review
            // 2026-10-19: names.at() threw out_of_range and dilc died with
            // an empty log).
            error = std::string("internal: the MSL emitter failed (") + x.what() + "); please report it";
            return std::string();
        }
    }
};

MslResult translate(const std::string& glsl, bool builtin, MslStage stage, const std::string& entry,
                    const std::string& ns, const glsl::EffectIface* iface = nullptr)
{
    MslResult     r;
    glsl::Options opt;
    opt.builtin    = builtin;
    opt.iface      = iface;
    ParseResult pr = glsl::parse(glsl, opt, stage == MslStage::Vertex);
    if (!pr.ok)
    {
        r.error = pr.error;
        return r;
    }
    Gen g(pr.shader, !builtin, stage, entry, ns);
    r.source = g.run(r.error);
    if (!r.error.empty())
    {
        r.source.clear();
        return r;
    }
    r.ok           = true;
    r.uniforms     = g.uniforms;
    r.uniform_size = g.usize;
    return r;
}

// "line N: ..." with N reduced by the wrapper lines the caller prepended, so
// the error names the user's line (dilc review pass 2, 2026-10-18).
void shift_error_line(std::string& err, int offset)
{
    if (offset <= 0 || err.compare(0, 5, "line ") != 0)
        return;
    char*          end = nullptr;
    const long     ln  = strtol(err.c_str() + 5, &end, 10);
    if (!end || *end != ':' || ln <= offset)
        return;
    err = "line " + std::to_string(ln - offset) + (err.c_str() + (end - err.c_str()));
}

} // namespace

MslResult glsl_to_msl(const std::string& glsl, const glsl::EffectIface* iface)
{
    return translate(glsl, false, MslStage::Fragment, "dil_effect", "", iface);
}

MslResult builtin_to_msl(const std::string& glsl, MslStage stage, const std::string& name, int line_offset)
{
    MslResult r = translate(glsl, true, stage, "dil_" + name, "dil_" + name + "_ns");
    if (!r.ok)
        shift_error_line(r.error, line_offset);
    return r;
}

MslResult effect_builtin_to_msl(const std::string& glsl, const std::string& name)
{
    return translate(glsl, false, MslStage::Fragment, "dil_" + name, "dil_" + name + "_ns");
}

} // namespace dilc
