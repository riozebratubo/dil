// dilc's shared GLSL-subset front end.
//
// A ShaderEffect's `fragment { ... }` is GLSL ES, checked against the documented
// subset (dil/README.md, "Layers and effects"; the list is at the top of
// dil_hlsl.h). Two back ends stand on this file:
//
//   dil_hlsl.cpp   rewrites the token stream into HLSL for Direct3D 11. Its
//                  rewrite is token-based, but it runs parse() first, for the
//                  checks only a tree can make.
//   dil_spirv.cpp  builds from the tree itself: parse() types the shader,
//                  with every name bound, every implicit conversion and every
//                  scalar-to-vector widening written out as a node, so the
//                  emitter has no typing rules of its own.
//
// Both run check_subset() and then parse(), so a shader one backend refuses is
// refused by the other, in the same words -- a .dil that compiles for Windows
// compiles for Linux too. What is outside the subset is said here and nowhere
// else: check_subset() for what a token shows (unsupported words, `^^`,
// preprocessor lines beyond #version / #extension, which are dropped), parse()
// for what needs a tree (arrays, `v[i] = x`, `break` outside a loop,
// redeclaring the interface's names). In Options::builtin mode, for DIL's own
// shaders, mat4, sampler2D, `uniform`, `in`/`out` and `layout(...)`
// declarations are allowed on top. Implicit int -> float and int -> uint
// conversions are accepted (GLSL 3.30's, which is what desktop GL compiles a
// ShaderEffect with).

#pragma once

#include <deque>
#include <memory>
#include <string>
#include <vector>

namespace dilc {
namespace glsl {

//-----------------------------------------------------------------------------
// Tokens
//-----------------------------------------------------------------------------

enum class T { Ident, Number, Punct, Space, Comment, Preproc };

struct Tk
{
    T           kind;
    std::string text;
    int         line;
    size_t      pos = 0;   // byte offset of the token's first character in `s`
};

// Every character of `s` ends up in exactly one token, so concatenating the
// texts gives `s` back (dil_hlsl.cpp relies on that to keep the layout).
std::vector<Tk> tokenize(const std::string& s);

//-----------------------------------------------------------------------------
// A ShaderEffect's own interface
//-----------------------------------------------------------------------------
//
// Past u0..u7 and `source`, a ShaderEffect may declare uniforms of its own, as
// an older shader does -- `uniform float time; uniform vec4 tint; uniform
// sampler2D map;` -- and the element sets them by name (`time: root.t`). dilc
// takes the declarations out of the text (effect_interface()) and lays them
// out: the numbers in the effect's 64-byte block, std140's way (a vec2 on an
// even float, a vec3 or vec4 on a whole vec4), the samplers in slots 1 to 3.
// Every emitter then reads them from there, as it reads u0..u7 and `source`.

struct EffectUniform
{
    std::string name;
    int         n      = 1;   // float, vec2, vec3, vec4
    int         offset = 0;   // in floats, into the block's 16
    int         line   = 0;
};

struct EffectSampler
{
    std::string name;
    int         slot = 1;     // 1..3: GL unit, D3D11 t<slot>, Vulkan binding 2 + slot, Metal [[texture(2 + slot)]]
    int         line = 0;
};

struct EffectIface
{
    std::vector<EffectUniform> uniforms;
    std::vector<EffectSampler> samplers;
    bool                       uses_u = false;   // u0..u7 are read
};

// Reads a ShaderEffect fragment's `uniform` declarations and lays them out;
// `stripped` is the text without them (blank in their place, so line numbers
// hold). The predeclared names declared by a shader -- `uniform sampler2D source;`,
// `uniform lowp float dil_Opacity;`, `varying highp vec2 dil_TexCoord0;` -- are
// taken out and need nothing. False with `error` ("line 3: ...") when a
// declaration is not one DIL takes or the block overflows.
bool effect_interface(const std::string& glsl, EffectIface& out, std::string& stripped, std::string& error);

// What the GL backend compiles and what every backend's translation is
// registered under: `stripped` after a #define per name onto the block and the
// texture units the GL backend declares (uU[0..3], uTex1..3).
std::string effect_gl_text(const EffectIface& f, const std::string& stripped);

// A ShaderEffect's vertex stage. Its declarations go into the
// same layout as the fragment's -- a uniform in both is one uniform, of one
// type -- and it may declare no sampler. The predeclared names (dil_Matrix, dil_Vertex,
// dil_MultiTexCoord0, dil_TexCoord0) are taken out.
bool effect_interface_vertex(const std::string& glsl, EffectIface& f, std::string& stripped, std::string& error);

// The vertex stage as a built-in vertex shader, for builtin_to_spirv() and
// builtin_to_msl(): the uniform block { mat4 dil_Matrix; vec4 dil_u0..dil_u3;
// float dil_Opacity; } (std140: 0, 64, 80, 96, 112, 128; 144 bytes), aPos, aUV,
// aCol at locations 0..2, dil_TexCoord0 written at location 0 and the colour at
// 1. The shader's names onto the block are rewritten in the text.
std::string effect_vertex_builtin_text(const EffectIface& f, const std::string& stripped);

// How many lines effect_vertex_builtin_text() puts BEFORE the shader's own
// text: what builtin_to_spirv/builtin_to_msl must subtract (their line_offset
// parameter) so an error names the user's line, not the wrapper's (dilc
// review pass 2, 2026-10-18).
int effect_vertex_prefix_lines(const EffectIface& f);

struct Options
{
    // DIL's own built-in shaders: also `uniform`, `in`, `out`, `layout`,
    // sampler2D, mat4 and gl_Position.
    bool builtin = false;

    // A ShaderEffect's vertex stage: gl_Position may be written.
    bool vertex = false;

    // A ShaderEffect's own uniforms and samplers, laid out.
    const EffectIface* iface = nullptr;

    // The text is a rewrite dilc made of the shader (dil_hlsl.cpp's
    // lower_do_while()): a variable called dil_... in it is dilc's own.
    bool own_names = false;
};

// The first construct outside the subset, as "line 4: `mat3` is outside the
// ShaderEffect subset: matrix types are not translated; see ...". False and
// `error` set when there is one. Walks the tokens the way the HLSL translator
// does (precision statements skipped, `texture(source, ...)` checked as a
// call), so what it reports first is what the translator reported first.
bool check_subset(const std::vector<Tk>& tokens, const Options& opt, std::string& error);

//-----------------------------------------------------------------------------
// Types
//-----------------------------------------------------------------------------

enum class Base { Void, Bool, Int, UInt, Float, Sampler };

struct Type
{
    Base base = Base::Void;
    int  n    = 1;       // vector size 1..4 (1 is a scalar)
    bool mat4 = false;   // a 4x4 float matrix (builtin mode only); n is 4

    bool is_void() const { return base == Base::Void; }
    bool is_scalar() const { return base != Base::Void && base != Base::Sampler && n == 1 && !mat4; }
    bool is_vector() const { return n > 1 && !mat4; }
    bool is_numeric() const { return base == Base::Int || base == Base::UInt || base == Base::Float; }
    bool operator==(const Type& o) const { return base == o.base && n == o.n && mat4 == o.mat4; }
    bool operator!=(const Type& o) const { return !(*this == o); }
    Type with_base(Base b) const { Type t = *this; t.base = b; return t; }
    Type with_n(int k) const { Type t = *this; t.n = k; return t; }
    std::string name() const;   // "vec3", "ivec2", "float", ...
};

//-----------------------------------------------------------------------------
// The AST
//-----------------------------------------------------------------------------

enum class Storage
{
    Local,       // a local variable (or a function's `in` parameter, copied to one)
    Global,      // a module-scope variable the shader declared (Private)
    Param,       // a function parameter
    Input,       // `in` (location), or dil_TexCoord0
    Output,      // `out` (location), fColor, gl_Position
    Uniform,     // a loose `uniform` (builtin mode): a member of the uniform block
    Sampler,     // `source`, or a `uniform sampler2D`
    EffectU,     // u0..u7 of a ShaderEffect (a float in the uniform block)
    EffectOpacity, // dil_Opacity
};

enum class ParamDir { In, Out, InOut };

struct Expr;
struct Stmt;
using ExprP = std::unique_ptr<Expr>;
using StmtP = std::unique_ptr<Stmt>;

struct Var
{
    std::string name;
    Type        type;
    Storage     storage  = Storage::Local;
    bool        is_const = false;
    int         line     = 0;
    int         location = -1;       // Input / Output
    int         binding  = -1;       // Sampler
    int         index    = 0;        // EffectU: its first float in the block, 0..15 (n of them)
    bool        position = false;    // Output: gl_Position
    ParamDir    dir      = ParamDir::In;   // Param
    ExprP       init;                // Local / Global
    // Emitter state.
    unsigned    id  = 0;             // the OpVariable (or OpFunctionParameter)
    int         member = -1;         // Uniform: the member's index in the block
};

enum class Ek
{
    Lit,        // value in `u`/`f`, type float/int/uint/bool
    Var,        // `var`
    Unary,      // op = "-", "!", "~", "+"; args[0]
    Binary,     // op; args[0], args[1] of one type (or both float vec for mat4 * vec4)
    Logic,      // op = "&&" or "||"; bool operands
    Assign,     // op = "=" or the compound's operator without '='; args[0] lvalue, args[1]
    Cond,       // args[0] ? args[1] : args[2]
    Call,       // `fn`, args matched to its parameters
    Ctor,       // type(args...)
    Builtin,    // `name`, args already converted to the types the instruction wants
    Swizzle,    // args[0].comps
    Index,      // args[0][args[1]] on a vector
    Texture,    // texture(sampler var, coord): `var`, args[0]
    IncDec,     // op = "++" or "--", `prefix`; args[0] lvalue
    Comma,      // args[0], args[1]
    Convert,    // args[0] converted to `type` (scalar or vector of the same size)
    Splat,      // scalar args[0] widened to a vector of `type`
};

struct Func;

struct Expr
{
    Ek                  kind = Ek::Lit;
    Type                type;
    int                 line = 0;
    std::string         op;
    std::string         name;       // Builtin
    double              f = 0;      // Lit (float)
    long long           i = 0;      // Lit (int, uint), bool as 0/1
    Var*                var = nullptr;
    Func*               fn  = nullptr;
    bool                prefix = false;
    std::vector<int>    comps;
    std::vector<ExprP>  args;
};

enum class Sk { Block, Decl, Expr, If, For, While, DoWhile, Return, Break, Continue, Discard, Empty };

struct Stmt
{
    Sk                 kind = Sk::Empty;
    int                line = 0;
    std::vector<StmtP> body;          // Block; For: [init] when present
    std::vector<Var*>  vars;          // Decl: each with its initialiser in var->init
    ExprP              expr;          // Expr, Return (may be null), If / While / DoWhile / For condition
    ExprP              step;          // For
    StmtP              then_s, else_s;   // If; the body of a loop is then_s
    StmtP              init;          // For
};

struct Func
{
    std::string          name;
    Type                 ret;
    int                  line = 0;
    std::vector<Var*>    params;
    bool                 defined = false;
    StmtP                body;
    std::vector<Var*>    locals;      // every Local declared in the body, in order
    size_t               body_end = 0;   // the byte offset of the body's closing `}`
    unsigned             id = 0;      // emitter
};

struct Shader
{
    std::deque<Var>                 vars;      // storage for every Var (stable addresses)
    std::vector<Var*>               globals;   // declaration order: interface, uniforms, Private
    std::vector<std::unique_ptr<Func>> funcs;
    Func*                           main = nullptr;
    bool                            builtin = false;
    bool                            vertex  = false;
};

// A whole-vector `==` / `!=`: GLSL folds the lanes into ONE bool (all equal /
// any differ), HLSL's operator compares per component, so the token rewrite
// must wrap the expression in all() / any() (dilc review pass 2, 2026-10-18).
// `begin` and `end` are the byte range of `a == b` in the source text,
// [begin, end), as tokenize() counts bytes.
struct VecCompare
{
    size_t begin = 0;
    size_t end   = 0;
    bool   eq    = true;   // `==`; false is `!=`
};

// What the token rewrite into HLSL needs to know about one token that only
// the tree can tell (dilc review 2026-10-19): which function a name calls or
// declares, and how a literal's value reads. `pos` is the token's first byte,
// as tokenize() counts.
struct TokenFact
{
    enum Kind
    {
        UserFn,    // the name of a call to, or a declaration of, `fn`
        Builtin,   // the name of a call to the built-in `name` (the tree's: atan2 for two-argument atan)
        IntLit,    // an int literal whose 32-bit value is `value` (the source spells it unsigned: 0xFFFFFFFF)
        // An unsigned `/` or `%`, which the HLSL rewrite writes as a call of
        // dil_udiv / dil_umod (Parser::unsigned_division() has why). At the
        // operator: UDivComma between two operands a TokenWrap puts the call
        // around; UDivAssign for `/=` and `%=`, `name` the function and
        // `value` the byte where the left side starts.
        UDivComma,
        UDivAssign,
    };
    size_t      pos   = 0;
    Kind        kind  = UserFn;
    const Func* fn    = nullptr;
    std::string name;
    Type        arg;          // Builtin: the first argument's type, as converted
    long long   value = 0;
};

// Text the HLSL rewrite puts around a source range [begin, end) (tokenize()'s
// byte offsets): `open` before the token that starts at `begin`, `close` after
// the one that ends at `end`. A partly consumed constructor argument
// (`vec3(v2, v2)` -> `(v2).x`), a scalar made from a vector (`float(v)` ->
// `(v).x`), a name for an unnamed prototype parameter, the `return` a
// function that ends in `discard` needs on Direct3D.
struct TokenWrap
{
    size_t      begin = 0;
    size_t      end   = 0;
    std::string open;
    std::string close;
};

// A do-while that a `break` or a `return` can leave, as byte offsets into the
// source text (tokenize()'s): `do` at do_pos, its body up to while_pos, the
// condition with its parentheses in [cond_begin, cond_end), the `;` that ends
// it at semi_pos. fxc compiles these wrongly, so the HLSL rewrite writes them
// as a `for` first (lower_do_while() in dil_hlsl.cpp).
struct DoLoopRange
{
    size_t do_pos     = 0;
    size_t while_pos  = 0;
    size_t cond_begin = 0;
    size_t cond_end   = 0;
    size_t semi_pos   = 0;
};

struct ParseResult
{
    bool        ok = false;
    std::string error;   // "line N: ..." when !ok
    Shader      shader;
    std::vector<VecCompare> vec_compares;   // every vector == / != in the text
    std::vector<TokenFact>  facts;          // for dil_hlsl.cpp
    std::vector<TokenWrap>  wraps;          // for dil_hlsl.cpp
    std::vector<DoLoopRange> do_loops;      // for dil_hlsl.cpp
};

// Whether `n` names one of GLSL's built-in functions (ES 3.00 / 3.30), the
// subset's or not: a shader's own function of that name is renamed by the
// writers that need it (GL, HLSL).
bool is_builtin_function_name(const std::string& n);

// Tokenizes, checks (check_subset) and parses `glsl`, binding names and typing
// every expression. Never throws; reports the first error. `vertex` only
// matters in builtin mode (what gl_Position is).
ParseResult parse(const std::string& glsl, const Options& opt, bool vertex = false);

struct GlesResult
{
    bool        ok = false;
    std::string error;    // "line N: ..." when !ok, like the translators
    std::string source;   // regenerated GLSL, valid as ES 3.00 and 3.30 core
};

// Runs the shared front end and re-emits the checked tree as GLSL for the GL
// backend to register in place of the user's text, the way SPIR-V/HLSL/MSL
// never compile the original: conversions made explicit, texture2D normalized
// to texture, module-scope initialisers that read uniforms moved into main,
// and names GLSL reserves for itself or that redefine a built-in renamed
// (dilc review pass 2, 2026-10-18). The interface is written with the names
// dil/render/dil_gl.cpp's preludes declare -- vUV, uTex, uTex1..3, uU[k].x --
// so the text needs none of their #defines and no effect_gl_text() (dilc
// review 2026-10-19), and a shader's own name that a prelude declares (vUV,
// uU, aPos, ...) is renamed.
GlesResult glsl_to_gles(const std::string& glsl, const EffectIface* iface = nullptr, bool vertex = false);

} // namespace glsl
} // namespace dilc
