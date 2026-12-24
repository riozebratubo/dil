#include "dil_spirv.h"

#include "dil_glsl_subset.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <stdexcept>

// SPIR-V from the checked GLSL front end. Nothing here knows GLSL's typing
// rules: dil_glsl_subset.cpp wrote every conversion and widening into the AST,
// so each node maps to a few instructions.
//
// The shape of the output:
//   * every local variable is an OpVariable in the function's first block;
//   * `in` parameters are copied into such a variable on entry; `out` and
//     `inout` ones are pointers, and the caller copies in and out through a
//     temporary, so any lvalue (a swizzle too) can be passed;
//   * globals are Private variables, initialised by the entry point before it
//     calls the shader's main(); that wrapper also zeroes the outputs;
//   * structured control flow: every if gets an OpSelectionMerge, every loop an
//     OpLoopMerge with its continue block; code after a break / continue /
//     return / discard goes into a fresh (unreachable) block, which SPIR-V
//     allows and which keeps every block well formed.

namespace dilc {

namespace {

using namespace glsl;
using Words = std::vector<uint32_t>;

// Opcodes and enumerants used (SPIR-V 1.0).
enum Op : uint16_t
{
    OpUndef = 1, OpName = 5, OpExtInstImport = 11, OpExtInst = 12, OpMemoryModel = 14, OpEntryPoint = 15,
    OpExecutionMode = 16, OpCapability = 17, OpTypeVoid = 19, OpTypeBool = 20, OpTypeInt = 21, OpTypeFloat = 22,
    OpTypeVector = 23, OpTypeMatrix = 24, OpTypeImage = 25, OpTypeSampledImage = 27, OpTypeArray = 28,
    OpTypeStruct = 30, OpTypePointer = 32, OpTypeFunction = 33, OpConstantTrue = 41, OpConstantFalse = 42,
    OpConstant = 43, OpConstantComposite = 44, OpConstantNull = 46, OpFunction = 54, OpFunctionParameter = 55,
    OpFunctionEnd = 56, OpFunctionCall = 57, OpVariable = 59, OpLoad = 61, OpStore = 62, OpAccessChain = 65,
    OpDecorate = 71, OpMemberDecorate = 72, OpVectorExtractDynamic = 77, OpVectorShuffle = 79,
    OpCompositeConstruct = 80, OpCompositeExtract = 81, OpImageSampleImplicitLod = 87, OpImageSampleExplicitLod = 88, OpConvertFToU = 109,
    OpConvertFToS = 110, OpConvertSToF = 111, OpConvertUToF = 112, OpBitcast = 124, OpSNegate = 126,
    OpFNegate = 127, OpIAdd = 128, OpFAdd = 129, OpISub = 130, OpFSub = 131, OpIMul = 132, OpFMul = 133,
    OpUDiv = 134, OpSDiv = 135, OpFDiv = 136, OpUMod = 137, OpSRem = 138, OpMatrixTimesVector = 145,
    OpDot = 148, OpAny = 154, OpAll = 155, OpIsNan = 156, OpIsInf = 157, OpLogicalEqual = 164,
    OpLogicalNotEqual = 165, OpLogicalOr = 166, OpLogicalAnd = 167, OpLogicalNot = 168, OpSelect = 169,
    OpIEqual = 170, OpINotEqual = 171, OpUGreaterThan = 172, OpSGreaterThan = 173, OpUGreaterThanEqual = 174,
    OpSGreaterThanEqual = 175, OpULessThan = 176, OpSLessThan = 177, OpULessThanEqual = 178,
    OpSLessThanEqual = 179, OpFOrdEqual = 180, OpFUnordNotEqual = 183, OpFOrdLessThan = 184,
    OpFOrdGreaterThan = 186, OpFOrdLessThanEqual = 188, OpFOrdGreaterThanEqual = 190,
    OpShiftRightLogical = 194, OpShiftRightArithmetic = 195, OpShiftLeftLogical = 196, OpBitwiseOr = 197,
    OpBitwiseXor = 198, OpBitwiseAnd = 199, OpNot = 200, OpDPdx = 207, OpDPdy = 208, OpFwidth = 209, OpPhi = 245,
    OpLoopMerge = 246, OpSelectionMerge = 247, OpLabel = 248, OpBranch = 249, OpBranchConditional = 250,
    OpKill = 252, OpReturn = 253, OpReturnValue = 254, OpUnreachable = 255,
};

enum
{
    CapShader = 1,
    SC_UniformConstant = 0, SC_Input = 1, SC_Uniform = 2, SC_Output = 3, SC_Private = 6, SC_Function = 7,
    DecBlock = 2, DecColMajor = 5, DecArrayStride = 6, DecMatrixStride = 7, DecBuiltIn = 11, DecFlat = 14,
    DecLocation = 30, DecBinding = 33, DecDescriptorSet = 34, DecOffset = 35,
    BuiltInPosition = 0,
    ModelVertex = 0, ModelFragment = 4,
    ModeOriginUpperLeft = 7,
};

// GLSL.std.450
enum Gl : uint32_t
{
    GRound = 1, GRoundEven = 2, GTrunc = 3, GFAbs = 4, GSAbs = 5, GFSign = 6, GSSign = 7, GFloor = 8, GCeil = 9, GFract = 10,
    GRadians = 11, GDegrees = 12, GSin = 13, GCos = 14, GTan = 15, GAsin = 16, GAcos = 17, GAtan = 18,
    GSinh = 19, GCosh = 20, GTanh = 21, GAsinh = 22, GAcosh = 23, GAtanh = 24, GAtan2 = 25, GPow = 26, GExp = 27, GLog = 28, GExp2 = 29, GLog2 = 30,
    GSqrt = 31, GInverseSqrt = 32, GFMin = 37, GUMin = 38, GSMin = 39, GFMax = 40, GUMax = 41, GSMax = 42,
    GFClamp = 43, GUClamp = 44, GSClamp = 45, GFMix = 46, GStep = 48, GSmoothStep = 49, GFma = 50, GModf = 35,
    GLength = 66, GDistance = 67, GCross = 68, GNormalize = 69, GFaceForward = 70, GReflect = 71, GRefract = 72,
};

void put(Words& w, uint16_t op, std::initializer_list<uint32_t> operands)
{
    w.push_back(((uint32_t)(operands.size() + 1) << 16) | op);
    w.insert(w.end(), operands.begin(), operands.end());
}

void put(Words& w, uint16_t op, const Words& operands)
{
    w.push_back(((uint32_t)(operands.size() + 1) << 16) | op);
    w.insert(w.end(), operands.begin(), operands.end());
}

Words str_words(const std::string& s)
{
    Words out((s.size() + 4) / 4, 0);
    memcpy(out.data(), s.data(), s.size());
    return out;
}

uint32_t f32_bits(float f)
{
    uint32_t b;
    memcpy(&b, &f, 4);
    return b;
}

struct Failure
{
    std::string msg;
};

[[noreturn]] void bail(int line, const std::string& what)
{
    throw Failure{ "line " + std::to_string(line) + ": " + what };
}

//-----------------------------------------------------------------------------
// The module under construction
//-----------------------------------------------------------------------------

struct Module
{
    uint32_t bound = 1;
    Words    caps, imports, memmodel, entries, modes, names, annots, globals, funcs;

    std::map<std::string, uint32_t> cache;   // types and constants

    uint32_t fresh() { return bound++; }

    uint32_t type_void() { return cached("void", [&](uint32_t id) { put(globals, OpTypeVoid, { id }); }); }

    template <class F> uint32_t cached(const std::string& key, F make)
    {
        auto it = cache.find(key);
        if (it != cache.end())
            return it->second;
        const uint32_t id = fresh();
        make(id);
        cache[key] = id;
        return id;
    }

    uint32_t scalar_type(Base b)
    {
        switch (b)
        {
        case Base::Bool:  return cached("bool", [&](uint32_t id) { put(globals, OpTypeBool, { id }); });
        case Base::Int:   return cached("int", [&](uint32_t id) { put(globals, OpTypeInt, { id, 32, 1 }); });
        case Base::UInt:  return cached("uint", [&](uint32_t id) { put(globals, OpTypeInt, { id, 32, 0 }); });
        case Base::Float: return cached("float", [&](uint32_t id) { put(globals, OpTypeFloat, { id, 32 }); });
        default:          return type_void();
        }
    }

    uint32_t type(const Type& t)
    {
        if (t.base == Base::Void)
            return type_void();
        if (t.mat4)
        {
            const uint32_t col = type(Type{ Base::Float, 4, false });
            return cached("mat4", [&](uint32_t id) { put(globals, OpTypeMatrix, { id, col, 4 }); });
        }
        const uint32_t sc = scalar_type(t.base);
        if (t.n == 1)
            return sc;
        return cached("vec" + std::to_string((int)t.base) + "_" + std::to_string(t.n),
                      [&](uint32_t id) { put(globals, OpTypeVector, { id, sc, (uint32_t)t.n }); });
    }

    uint32_t pointer(uint32_t sc, uint32_t to)
    {
        return cached("ptr" + std::to_string(sc) + "_" + std::to_string(to),
                      [&](uint32_t id) { put(globals, OpTypePointer, { id, sc, to }); });
    }

    uint32_t function_type(uint32_t ret, const std::vector<uint32_t>& params)
    {
        std::string key = "fn" + std::to_string(ret);
        for (uint32_t p : params)
            key += "_" + std::to_string(p);
        return cached(key, [&](uint32_t id) {
            Words w = { id, ret };
            w.insert(w.end(), params.begin(), params.end());
            put(globals, OpTypeFunction, w);
        });
    }

    uint32_t const_u32(uint32_t v)
    {
        const uint32_t t = scalar_type(Base::UInt);
        return cached("cu" + std::to_string(v), [&](uint32_t id) { put(globals, OpConstant, { t, id, v }); });
    }
    uint32_t const_i32(int32_t v)
    {
        const uint32_t t = scalar_type(Base::Int);
        return cached("ci" + std::to_string(v), [&](uint32_t id) { put(globals, OpConstant, { t, id, (uint32_t)v }); });
    }
    uint32_t const_f32(float v)
    {
        const uint32_t t = scalar_type(Base::Float);
        return cached("cf" + std::to_string(f32_bits(v)), [&](uint32_t id) { put(globals, OpConstant, { t, id, f32_bits(v) }); });
    }
    uint32_t const_bool(bool v)
    {
        const uint32_t t = scalar_type(Base::Bool);
        return cached(v ? "ctrue" : "cfalse", [&](uint32_t id) { put(globals, v ? OpConstantTrue : OpConstantFalse, { t, id }); });
    }
    uint32_t const_null(const Type& t)
    {
        const uint32_t ty = type(t);
        return cached("null" + std::to_string(ty), [&](uint32_t id) { put(globals, OpConstantNull, { ty, id }); });
    }
    uint32_t const_scalar(Base b, double v)
    {
        switch (b)
        {
        case Base::Float: return const_f32((float)v);
        case Base::Int:   return const_i32((int32_t)v);
        case Base::UInt:  return const_u32((uint32_t)v);
        default:          return const_bool(v != 0);
        }
    }
    // `v` in every component of a (vector) type.
    uint32_t const_splat(const Type& t, double v)
    {
        const uint32_t s = const_scalar(t.base, v);
        if (t.n == 1)
            return s;
        const uint32_t ty = type(t);
        return cached("splat" + std::to_string(ty) + "_" + std::to_string(s), [&](uint32_t id) {
            Words w = { ty, id };
            for (int i = 0; i < t.n; ++i)
                w.push_back(s);
            put(globals, OpConstantComposite, w);
        });
    }
};

//-----------------------------------------------------------------------------
// The generator
//-----------------------------------------------------------------------------

struct LValue
{
    uint32_t         ptr = 0;
    uint32_t         sc  = SC_Function;
    Type             base;
    bool             swz = false;
    std::vector<int> comps;
};

struct Gen
{
    Module&     m;
    Shader&     sh;
    SpirvStage  stage;
    bool        implicit_lod = false;   // texture() by the implicit lookup (a built-in fragment shader)

    // The current function.
    Words    vars, body;
    uint32_t cur         = 0;
    bool     terminated  = false;
    uint32_t break_to    = 0;
    uint32_t continue_to = 0;
    Func*    fn          = nullptr;

    uint32_t glsl_ext = 0;
    uint32_t block_var = 0;   // the uniform block
    std::vector<uint32_t> interface_ids;
    std::vector<uint32_t> block_member_types;
    std::vector<SpirvUniform> uniforms;
    uint32_t block_size = 0;
    uint32_t main_id = 0;

    Gen(Module& mod, Shader& s, SpirvStage st) : m(mod), sh(s), stage(st) {}

    //-- the function builder ------------------------------------------------

    void raw(uint16_t op, std::initializer_list<uint32_t> o) { put(body, op, o); }
    void raw(uint16_t op, const Words& o) { put(body, op, o); }

    // Starts a fresh block if the last one ended, so what follows a `break` is
    // still somewhere.
    void open()
    {
        if (!terminated)
            return;
        const uint32_t l = m.fresh();
        put(body, OpLabel, { l });
        cur        = l;
        terminated = false;
    }

    uint32_t emit(uint16_t op, uint32_t type, std::initializer_list<uint32_t> o)
    {
        open();
        const uint32_t id = m.fresh();
        Words          w  = { type, id };
        w.insert(w.end(), o.begin(), o.end());
        put(body, op, w);
        return id;
    }
    uint32_t emit(uint16_t op, uint32_t type, const Words& o)
    {
        open();
        const uint32_t id = m.fresh();
        Words          w  = { type, id };
        w.insert(w.end(), o.begin(), o.end());
        put(body, op, w);
        return id;
    }

    void term(uint16_t op, std::initializer_list<uint32_t> o)
    {
        open();
        put(body, op, o);
        terminated = true;
    }

    void start(uint32_t label)
    {
        put(body, OpLabel, { label });
        cur        = label;
        terminated = false;
    }

    uint32_t local_var(const Type& t)
    {
        const uint32_t id = m.fresh();
        put(vars, OpVariable, { m.pointer(SC_Function, m.type(t)), id, SC_Function });
        return id;
    }

    uint32_t ext(uint32_t type, uint32_t inst, const Words& args)
    {
        Words w = { glsl_ext, inst };
        w.insert(w.end(), args.begin(), args.end());
        return emit(OpExtInst, type, w);
    }

    //-- values --------------------------------------------------------------

    uint32_t ty(const Type& t) { return m.type(t); }

    // `id`, a value of type `from`, with its components converted to `to`.
    uint32_t convert(uint32_t id, const Type& from, Base to)
    {
        if (from.base == to)
            return id;
        const Type target = from.with_base(to);
        const uint32_t tt = ty(target);
        if (to == Base::Bool)
        {
            const uint32_t z = m.const_splat(from, 0);
            if (from.base == Base::Float)
                return emit(OpFUnordNotEqual, tt, { id, z });
            return emit(OpINotEqual, tt, { id, z });
        }
        if (from.base == Base::Bool)
            return emit(OpSelect, tt, { id, m.const_splat(target, 1), m.const_splat(target, 0) });
        if (to == Base::Float)
            return emit(from.base == Base::Int ? OpConvertSToF : OpConvertUToF, tt, { id });
        if (from.base == Base::Float)
            return emit(to == Base::Int ? OpConvertFToS : OpConvertFToU, tt, { id });
        return emit(OpBitcast, tt, { id });   // int <-> uint
    }

    uint32_t splat(uint32_t id, const Type& scalar, int n)
    {
        Words w;
        for (int i = 0; i < n; ++i)
            w.push_back(id);
        return emit(OpCompositeConstruct, ty(scalar.with_n(n)), w);
    }

    // True when evaluating `e` has no effect but its value, so both arms of a
    // conditional may be computed.
    static bool pure(const Expr& e)
    {
        if (e.kind == Ek::Call || e.kind == Ek::Assign || e.kind == Ek::IncDec || e.kind == Ek::Comma ||
            (e.kind == Ek::Builtin && e.name == "modf"))
            return false;
        for (const ExprP& a : e.args)
            if (!pure(*a))
                return false;
        return true;
    }

    //-- lvalues -------------------------------------------------------------

    static uint32_t storage_class(const Var& v)
    {
        switch (v.storage)
        {
        case Storage::Global: return SC_Private;
        case Storage::Output: return SC_Output;
        default:              return SC_Function;
        }
    }

    LValue lvalue(const Expr& e)
    {
        LValue l;
        if (e.kind == Ek::Var)
        {
            l.ptr  = e.var->id;
            l.sc   = storage_class(*e.var);
            l.base = e.var->type;
            return l;
        }
        // Swizzle of a variable.
        l       = lvalue(*e.args[0]);
        l.swz   = true;
        l.comps = e.comps;
        return l;
    }

    uint32_t lv_load(const LValue& l)
    {
        const uint32_t v = emit(OpLoad, ty(l.base), { l.ptr });
        if (!l.swz)
            return v;
        const Type rt = l.base.with_n((int)l.comps.size());
        if (l.comps.size() == 1)
            return emit(OpCompositeExtract, ty(rt), { v, (uint32_t)l.comps[0] });
        Words w = { v, v };
        for (int c : l.comps)
            w.push_back((uint32_t)c);
        return emit(OpVectorShuffle, ty(rt), w);
    }

    void lv_store(const LValue& l, uint32_t val)
    {
        if (!l.swz)
        {
            open();
            raw(OpStore, { l.ptr, val });
            return;
        }
        if (l.comps.size() == 1)
        {
            const uint32_t comp = ty(l.base.with_n(1));
            const uint32_t p    = emit(OpAccessChain, m.pointer(l.sc, comp), { l.ptr, m.const_i32(l.comps[0]) });
            raw(OpStore, { p, val });
            return;
        }
        const uint32_t old = emit(OpLoad, ty(l.base), { l.ptr });
        Words          w   = { old, val };
        for (int i = 0; i < l.base.n; ++i)
        {
            int idx = i;
            for (size_t k = 0; k < l.comps.size(); ++k)
                if (l.comps[k] == i)
                    idx = l.base.n + (int)k;
            w.push_back((uint32_t)idx);
        }
        const uint32_t nv = emit(OpVectorShuffle, ty(l.base), w);
        raw(OpStore, { l.ptr, nv });
    }

    //-- expressions ---------------------------------------------------------

    uint32_t load_var(const Var& v)
    {
        switch (v.storage)
        {
        case Storage::Uniform:
        {
            const uint32_t p = emit(OpAccessChain, m.pointer(SC_Uniform, ty(v.type)),
                                    { block_var, m.const_i32(v.member) });
            return emit(OpLoad, ty(v.type), { p });
        }
        case Storage::EffectU:
        {
            const uint32_t fl = ty(Type{ Base::Float, 1, false });
            if (v.type.n == 1)
            {
                const uint32_t p = emit(OpAccessChain, m.pointer(SC_Uniform, fl),
                                        { block_var, m.const_i32(0), m.const_i32(v.index / 4), m.const_i32(v.index % 4) });
                return emit(OpLoad, fl, { p });
            }
            // A vector of the shader's own: n floats of one vec4
            // of the block, from its offset.
            const uint32_t v4 = ty(Type{ Base::Float, 4, false });
            const uint32_t p  = emit(OpAccessChain, m.pointer(SC_Uniform, v4),
                                     { block_var, m.const_i32(0), m.const_i32(v.index / 4) });
            const uint32_t whole = emit(OpLoad, v4, { p });
            if (v.type.n == 4)
                return whole;
            Words w = { whole, whole };
            for (int k = 0; k < v.type.n; ++k)
                w.push_back((uint32_t)(v.index % 4 + k));
            return emit(OpVectorShuffle, ty(v.type), w);
        }
        case Storage::EffectOpacity:
        {
            const uint32_t fl = ty(Type{ Base::Float, 1, false });
            const uint32_t p  = emit(OpAccessChain, m.pointer(SC_Uniform, fl), { block_var, m.const_i32(1) });
            return emit(OpLoad, fl, { p });
        }
        default:
            return emit(OpLoad, ty(v.type), { v.id });
        }
    }

    uint32_t arith(const std::string& op, const Type& t, uint32_t a, uint32_t b)
    {
        const uint32_t tt = ty(t);
        const bool     f  = t.base == Base::Float;
        const bool     u  = t.base == Base::UInt;
        if (op == "+") return emit(f ? OpFAdd : OpIAdd, tt, { a, b });
        if (op == "-") return emit(f ? OpFSub : OpISub, tt, { a, b });
        if (op == "*") return emit(f ? OpFMul : OpIMul, tt, { a, b });
        if (op == "/") return emit(f ? OpFDiv : (u ? OpUDiv : OpSDiv), tt, { a, b });
        if (op == "%") return emit(u ? OpUMod : OpSRem, tt, { a, b });
        if (op == "&") return emit(OpBitwiseAnd, tt, { a, b });
        if (op == "|") return emit(OpBitwiseOr, tt, { a, b });
        if (op == "^") return emit(OpBitwiseXor, tt, { a, b });
        if (op == "<<") return emit(OpShiftLeftLogical, tt, { a, b });
        if (op == ">>") return emit(u ? OpShiftRightLogical : OpShiftRightArithmetic, tt, { a, b });
        bail(0, "internal: no instruction for `" + op + "`");
    }

    uint32_t compare(const std::string& op, const Type& t, uint32_t a, uint32_t b)
    {
        const Type     bt = Type{ Base::Bool, t.n, false };
        const uint32_t tt = ty(bt);
        uint16_t       code = 0;
        const bool     f = t.base == Base::Float, u = t.base == Base::UInt, bl = t.base == Base::Bool;
        if (op == "==") code = bl ? OpLogicalEqual : f ? OpFOrdEqual : OpIEqual;
        else if (op == "!=") code = bl ? OpLogicalNotEqual : f ? OpFUnordNotEqual : OpINotEqual;
        else if (op == "<") code = f ? OpFOrdLessThan : u ? OpULessThan : OpSLessThan;
        else if (op == ">") code = f ? OpFOrdGreaterThan : u ? OpUGreaterThan : OpSGreaterThan;
        else if (op == "<=") code = f ? OpFOrdLessThanEqual : u ? OpULessThanEqual : OpSLessThanEqual;
        else code = f ? OpFOrdGreaterThanEqual : u ? OpUGreaterThanEqual : OpSGreaterThanEqual;
        uint32_t r = emit(code, tt, { a, b });
        if (t.n > 1)   // == and != compare whole vectors
            r = emit(op == "==" ? OpAll : OpAny, ty(Type{ Base::Bool, 1, false }), { r });
        return r;
    }

    uint32_t builtin(const Expr& e)
    {
        // modf(x, out i): GLSL.std.450 Modf writes the whole part through a
        // pointer; a Function temporary, then stored to whatever `i` is (a
        // swizzle, a global), as call() does for an `out` argument.
        if (e.name == "modf")
        {
            const uint32_t x    = rv(*e.args[0]);
            const LValue   l    = lvalue(*e.args[1]);
            const uint32_t tmp  = local_var(e.type);
            const uint32_t frac = ext(ty(e.type), GModf, { x, tmp });
            lv_store(l, emit(OpLoad, ty(e.type), { tmp }));
            return frac;
        }
        std::vector<uint32_t> a;
        for (const ExprP& x : e.args)
            a.push_back(rv(*x));
        const std::string& nm = e.name;
        const uint32_t     rt = ty(e.type);
        const Type&        at = e.args[0]->type;
        const Words        args(a.begin(), a.end());

        static const std::map<std::string, uint32_t> direct = {
            { "floor", GFloor }, { "ceil", GCeil }, { "fract", GFract }, { "sqrt", GSqrt }, { "inversesqrt", GInverseSqrt },
            { "exp", GExp }, { "log", GLog }, { "exp2", GExp2 }, { "log2", GLog2 }, { "sin", GSin }, { "cos", GCos },
            { "tan", GTan }, { "asin", GAsin }, { "acos", GAcos }, { "atan", GAtan }, { "sinh", GSinh },
            { "cosh", GCosh }, { "tanh", GTanh }, { "radians", GRadians }, { "degrees", GDegrees },
            { "trunc", GTrunc }, { "round", GRound }, { "normalize", GNormalize }, { "length", GLength },
            { "pow", GPow }, { "atan2", GAtan2 }, { "distance", GDistance }, { "cross", GCross },
            { "reflect", GReflect }, { "step", GStep }, { "smoothstep", GSmoothStep }, { "fma", GFma },
            { "faceforward", GFaceForward }, { "refract", GRefract }, { "mix", GFMix },
            { "roundEven", GRoundEven }, { "asinh", GAsinh }, { "acosh", GAcosh }, { "atanh", GAtanh },
        };
        auto d = direct.find(nm);
        if (d != direct.end())
            return ext(rt, d->second, args);
        if (nm == "abs")
            return ext(rt, at.base == Base::Float ? GFAbs : GSAbs, args);
        if (nm == "sign")
            return ext(rt, at.base == Base::Float ? GFSign : GSSign, args);
        if (nm == "min")
            return ext(rt, at.base == Base::Float ? GFMin : at.base == Base::UInt ? GUMin : GSMin, args);
        if (nm == "max")
            return ext(rt, at.base == Base::Float ? GFMax : at.base == Base::UInt ? GUMax : GSMax, args);
        if (nm == "clamp")
            return ext(rt, at.base == Base::Float ? GFClamp : at.base == Base::UInt ? GUClamp : GSClamp, args);
        if (nm == "dot")
        {
            if (at.n == 1)
                return emit(OpFMul, rt, { a[0], a[1] });
            return emit(OpDot, rt, { a[0], a[1] });
        }
        if (nm == "mod")   // x - y * floor(x / y)
        {
            const uint32_t q  = emit(OpFDiv, rt, { a[0], a[1] });
            const uint32_t fl = ext(rt, GFloor, { q });
            const uint32_t pr = emit(OpFMul, rt, { a[1], fl });
            return emit(OpFSub, rt, { a[0], pr });
        }
        if (nm == "isnan") return emit(OpIsNan, rt, { a[0] });
        if (nm == "isinf") return emit(OpIsInf, rt, { a[0] });
        if (nm == "dFdx")  return emit(OpDPdx, rt, { a[0] });
        if (nm == "dFdy")  return emit(OpDPdy, rt, { a[0] });
        if (nm == "fwidth") return emit(OpFwidth, rt, { a[0] });
        if (nm == "floatBitsToInt" || nm == "floatBitsToUint" || nm == "intBitsToFloat" || nm == "uintBitsToFloat")
            return emit(OpBitcast, rt, { a[0] });
        bail(e.line, "internal: no instruction for `" + nm + "`");
    }

    uint32_t ctor(const Expr& e)
    {
        const Type& t = e.type;
        if (t.is_scalar())
            return convert(rv(*e.args[0]), e.args[0]->type, t.base);
        if (e.args.size() == 1)
        {
            const Expr& a  = *e.args[0];
            uint32_t    id = convert(rv(a), a.type, t.base);
            if (a.type.n == 1)
                return splat(id, t.with_n(1), t.n);
            if (a.type.n == t.n)
                return id;
            Words w = { id, id };
            for (int i = 0; i < t.n; ++i)
                w.push_back((uint32_t)i);
            return emit(OpVectorShuffle, ty(t), w);
        }
        Words parts;
        for (const ExprP& a : e.args)
            parts.push_back(convert(rv(*a), a->type, t.base));
        return emit(OpCompositeConstruct, ty(t), parts);
    }

    uint32_t call(const Expr& e)
    {
        Func&                 f = *e.fn;
        Words                 args;
        std::vector<LValue>   outs(e.args.size());
        std::vector<uint32_t> temps(e.args.size(), 0);
        for (size_t i = 0; i < e.args.size(); ++i)
        {
            const Var& pv = *f.params[i];
            if (pv.dir == ParamDir::In)
            {
                args.push_back(rv(*e.args[i]));
                continue;
            }
            outs[i]  = lvalue(*e.args[i]);
            temps[i] = local_var(pv.type);
            open();
            if (pv.dir == ParamDir::InOut)
                raw(OpStore, { temps[i], lv_load(outs[i]) });
            else
                raw(OpStore, { temps[i], m.const_null(pv.type) });
            args.push_back(temps[i]);
        }
        const uint32_t r = emit(OpFunctionCall, ty(f.ret), [&] {
            Words w = { f.id };
            w.insert(w.end(), args.begin(), args.end());
            return w;
        }());
        for (size_t i = 0; i < e.args.size(); ++i)
            if (f.params[i]->dir != ParamDir::In)
            {
                const uint32_t v = emit(OpLoad, ty(f.params[i]->type), { temps[i] });
                lv_store(outs[i], v);
            }
        return r;
    }

    uint32_t rv(const Expr& e)
    {
        switch (e.kind)
        {
        case Ek::Lit:
            switch (e.type.base)
            {
            case Base::Float: return m.const_f32((float)e.f);
            case Base::Int:   return m.const_i32((int32_t)e.i);
            case Base::UInt:  return m.const_u32((uint32_t)e.i);
            default:          return m.const_bool(e.i != 0);
            }
        case Ek::Var:
            return load_var(*e.var);
        case Ek::Unary:
        {
            const uint32_t a = rv(*e.args[0]);
            const uint32_t t = ty(e.type);
            if (e.op == "-") return emit(e.type.base == Base::Float ? OpFNegate : OpSNegate, t, { a });
            if (e.op == "!") return emit(OpLogicalNot, t, { a });
            return emit(OpNot, t, { a });
        }
        case Ek::Binary:
        {
            if (e.args[0]->type.mat4)
            {
                const uint32_t a = rv(*e.args[0]);
                const uint32_t b = rv(*e.args[1]);
                return emit(OpMatrixTimesVector, ty(e.type), { a, b });
            }
            const uint32_t a = rv(*e.args[0]);
            const uint32_t b = rv(*e.args[1]);
            const Type&    ot = e.args[0]->type;
            if (e.op == "<" || e.op == ">" || e.op == "<=" || e.op == ">=" || e.op == "==" || e.op == "!=")
                return compare(e.op, ot, a, b);
            return arith(e.op, e.type, a, b);
        }
        case Ek::Logic:
        {
            const Type     bt = Type{ Base::Bool, 1, false };
            const uint32_t b1 = ty(bt);
            const bool is_and = e.op == "&&";
            if (pure(*e.args[1]))
            {
                const uint32_t a = rv(*e.args[0]);
                const uint32_t b = rv(*e.args[1]);
                return emit(is_and ? OpLogicalAnd : OpLogicalOr, b1, { a, b });
            }
            const uint32_t a       = rv(*e.args[0]);
            // The block the branch leaves from: after dead code (a `return`
            // before a literal `true && f()`) the current one has ended, and
            // term_select() would open a fresh one -- the Phi then named a
            // block that is not a predecessor (dilc review 2026-10-19).
            open();
            const uint32_t lhs_blk = cur;
            const uint32_t rhs_blk = m.fresh(), merge = m.fresh();
            term_select(a, merge, is_and ? rhs_blk : merge, is_and ? merge : rhs_blk);
            start(rhs_blk);
            const uint32_t b       = rv(*e.args[1]);
            const uint32_t rhs_end = cur;
            term(OpBranch, { merge });
            start(merge);
            return emit(OpPhi, b1, { a, lhs_blk, b, rhs_end });
        }
        case Ek::Cond:
        {
            if (pure(*e.args[1]) && pure(*e.args[2]))
            {
                uint32_t c = rv(*e.args[0]);
                const uint32_t a = rv(*e.args[1]);
                const uint32_t b = rv(*e.args[2]);
                if (e.type.n > 1)   // SPIR-V 1.0: a vector select takes a vector condition
                    c = splat(c, Type{ Base::Bool, 1, false }, e.type.n);
                return emit(OpSelect, ty(e.type), { c, a, b });
            }
            const uint32_t c = rv(*e.args[0]);
            const uint32_t then_blk = m.fresh(), else_blk = m.fresh(), merge = m.fresh();
            term_select(c, merge, then_blk, else_blk);
            start(then_blk);
            const uint32_t a        = rv(*e.args[1]);
            const uint32_t then_end = cur;
            term(OpBranch, { merge });
            start(else_blk);
            const uint32_t b        = rv(*e.args[2]);
            const uint32_t else_end = cur;
            term(OpBranch, { merge });
            start(merge);
            return emit(OpPhi, ty(e.type), { a, then_end, b, else_end });
        }
        case Ek::Assign:
        {
            const LValue l = lvalue(*e.args[0]);
            if (e.op == "=")
            {
                const uint32_t v = rv(*e.args[1]);
                lv_store(l, v);
                return v;
            }
            const uint32_t old = lv_load(l);
            const uint32_t rhs = rv(*e.args[1]);
            const uint32_t v   = arith(e.op, e.type, old, rhs);
            lv_store(l, v);
            return v;
        }
        case Ek::IncDec:
        {
            const LValue   l   = lvalue(*e.args[0]);
            const uint32_t old = lv_load(l);
            const uint32_t one = m.const_splat(e.type, 1);
            const uint32_t nv  = arith(e.op == "++" ? "+" : "-", e.type, old, one);
            lv_store(l, nv);
            return e.prefix ? nv : old;
        }
        case Ek::Comma:
            rv(*e.args[0]);
            return rv(*e.args[1]);
        case Ek::Call:
            return call(e);
        case Ek::Ctor:
            return ctor(e);
        case Ek::Builtin:
            return builtin(e);
        case Ek::Convert:
        {
            const uint32_t a = rv(*e.args[0]);
            return convert(a, e.args[0]->type, e.type.base);
        }
        case Ek::Splat:
        {
            const uint32_t a = rv(*e.args[0]);
            return splat(a, e.args[0]->type, e.type.n);
        }
        case Ek::Swizzle:
        {
            const uint32_t v = rv(*e.args[0]);
            if (e.comps.size() == 1)
                return emit(OpCompositeExtract, ty(e.type), { v, (uint32_t)e.comps[0] });
            Words w = { v, v };
            for (int c : e.comps)
                w.push_back((uint32_t)c);
            return emit(OpVectorShuffle, ty(e.type), w);
        }
        case Ek::Index:
        {
            const uint32_t v = rv(*e.args[0]);
            uint32_t       i = rv(*e.args[1]);
            i                = convert(i, e.args[1]->type, Base::UInt);
            return emit(OpVectorExtractDynamic, ty(e.type), { v, i });
        }
        case Ek::Texture:
        {
            const uint32_t uv   = rv(*e.args[0]);
            const uint32_t simg = sampled_image_type();
            const uint32_t img  = emit(OpLoad, simg, { e.var->id });
            // A built-in fragment shader (the main program, a variant) draws pictures and
            // layers that may have a mip chain (Image.mipmap, layer.mipmap): the implicit
            // lookup, as GL's texture() is. With Lod 0 for these too, Vulkan never read a
            // level past the first -- a mipmapped picture drawn small was as aliased as
            // one without (samples/gfx, "mipmap off / on": the same tile twice).
            if (implicit_lod)
                return emit(OpImageSampleImplicitLod, ty(e.type), { img, uv });
            // Explicit Lod 0 on purpose: an effect's source has no mip chain,
            // so this reads exactly what GL's implicit lookup reads (and the
            // HLSL side's SampleLevel(..., 0) matches).
            return emit(OpImageSampleExplicitLod, ty(e.type), { img, uv, 2u /* Lod */, m.const_f32(0.0f) });
        }
        }
        bail(e.line, "internal: unhandled expression");
    }

    // if (c) goto then_l else goto else_l, merging at `merge`.
    void term_select(uint32_t c, uint32_t merge, uint32_t then_l, uint32_t else_l)
    {
        open();
        raw(OpSelectionMerge, { merge, 0 });
        term(OpBranchConditional, { c, then_l, else_l });
    }

    uint32_t sampled_image_type()
    {
        const uint32_t fl = m.scalar_type(Base::Float);
        const uint32_t im = m.cached("image2d", [&](uint32_t id) {
            put(m.globals, OpTypeImage, { id, fl, 1 /* 2D */, 0, 0, 0, 1, 0 });
        });
        return m.cached("simage2d", [&](uint32_t id) { put(m.globals, OpTypeSampledImage, { id, im }); });
    }

    //-- statements ----------------------------------------------------------

    void stmt(const Stmt& s)
    {
        switch (s.kind)
        {
        case Sk::Empty:
            return;
        case Sk::Block:
            for (const StmtP& c : s.body)
                stmt(*c);
            return;
        case Sk::Decl:
            for (Var* v : s.vars)
                if (v->init)
                {
                    const uint32_t val = rv(*v->init);
                    open();
                    raw(OpStore, { v->id, val });
                }
            return;
        case Sk::Expr:
            rv(*s.expr);
            return;
        case Sk::If:
        {
            const uint32_t c        = rv(*s.expr);
            const uint32_t then_blk = m.fresh();
            const uint32_t else_blk = s.else_s ? m.fresh() : 0;
            const uint32_t merge    = m.fresh();
            term_select(c, merge, then_blk, else_blk ? else_blk : merge);
            start(then_blk);
            stmt(*s.then_s);
            if (!terminated)
                term(OpBranch, { merge });
            if (else_blk)
            {
                start(else_blk);
                stmt(*s.else_s);
                if (!terminated)
                    term(OpBranch, { merge });
            }
            start(merge);
            return;
        }
        case Sk::For:
        case Sk::While:
        case Sk::DoWhile:
            loop(s);
            return;
        case Sk::Return:
            if (s.expr)
            {
                const uint32_t v = rv(*s.expr);
                term(OpReturnValue, { v });
            }
            else
                term(OpReturn, {});
            return;
        case Sk::Break:
            // The front end refuses `break` outside a loop; a branch to id 0
            // would be an invalid module, so a front-end regression fails here
            // rather than in the Vulkan driver.
            if (!break_to)
                bail(s.line, "internal: `break` outside a loop reached the emitter");
            term(OpBranch, { break_to });
            return;
        case Sk::Continue:
            if (!continue_to)
                bail(s.line, "internal: `continue` outside a loop reached the emitter");
            term(OpBranch, { continue_to });
            return;
        case Sk::Discard:
            if (stage != SpirvStage::Fragment)
                bail(s.line, "`discard` is for fragment shaders");
            term(OpKill, {});
            return;
        }
    }

    void loop(const Stmt& s)
    {
        if (s.kind == Sk::For && s.init)
            stmt(*s.init);
        const uint32_t header = m.fresh(), cond_blk = m.fresh(), body_blk = m.fresh(), cont = m.fresh(),
                       merge = m.fresh();
        const uint32_t saved_break = break_to, saved_continue = continue_to;
        open();
        term(OpBranch, { header });
        start(header);
        raw(OpLoopMerge, { merge, cont, 0 });
        if (s.kind == Sk::DoWhile)
        {
            term(OpBranch, { body_blk });
        }
        else
        {
            term(OpBranch, { cond_blk });
            start(cond_blk);
            if (s.expr)
            {
                const uint32_t c = rv(*s.expr);
                term(OpBranchConditional, { c, body_blk, merge });
            }
            else
                term(OpBranch, { body_blk });
        }
        break_to    = merge;
        continue_to = cont;
        start(body_blk);
        stmt(*s.then_s);
        if (!terminated)
            term(OpBranch, { cont });
        start(cont);
        if (s.kind == Sk::DoWhile)
        {
            const uint32_t c = rv(*s.expr);
            term(OpBranchConditional, { c, header, merge });
        }
        else
        {
            if (s.step)
                rv(*s.step);
            term(OpBranch, { header });
        }
        break_to    = saved_break;
        continue_to = saved_continue;
        start(merge);
        // cond_blk is unused by do-while: give it a body so the module is
        // still well formed is not needed, it is simply never created.
    }

    //-- functions -----------------------------------------------------------

    uint32_t param_type(const Var& v)
    {
        const uint32_t t = ty(v.type);
        return v.dir == ParamDir::In ? t : m.pointer(SC_Function, t);
    }

    void begin(Func* f)
    {
        fn = f;
        vars.clear();
        body.clear();
        terminated  = false;
        cur         = m.fresh();   // the entry label, written by finish()
        break_to    = continue_to = 0;
    }

    // OpFunction ... OpFunctionEnd around what was built.
    void finish(uint32_t id, uint32_t ret_type, uint32_t fn_type, const std::vector<std::pair<uint32_t, uint32_t>>& params,
                uint32_t entry_label, bool is_void)
    {
        if (!terminated)
        {
            if (is_void)
                put(body, OpReturn, {});
            else
                put(body, OpUnreachable, {});
        }
        put(m.funcs, OpFunction, { ret_type, id, 0, fn_type });
        for (auto& p : params)
            put(m.funcs, OpFunctionParameter, { p.first, p.second });
        put(m.funcs, OpLabel, { entry_label });
        m.funcs.insert(m.funcs.end(), vars.begin(), vars.end());
        m.funcs.insert(m.funcs.end(), body.begin(), body.end());
        put(m.funcs, OpFunctionEnd, {});
    }

    void gen_function(Func& f)
    {
        if (!f.defined)
            bail(f.line, "`" + f.name + "` is declared but never defined");
        begin(&f);
        const uint32_t entry = cur;
        std::vector<std::pair<uint32_t, uint32_t>> params;
        std::vector<uint32_t>                      ptypes;
        for (Var* v : f.params)
        {
            const uint32_t pt = param_type(*v);
            const uint32_t pid = m.fresh();
            params.push_back({ pt, pid });
            ptypes.push_back(pt);
            if (v->dir == ParamDir::In)
            {
                v->id = local_var(v->type);   // the copy the body works on
                put(body, OpStore, { v->id, pid });
            }
            else
                v->id = pid;
        }
        for (Var* v : f.locals)
            v->id = local_var(v->type);
        cur = entry;
        stmt(*f.body);
        finish(f.id, ty(f.ret), m.function_type(ty(f.ret), ptypes), params, entry, f.ret.is_void());
    }

    //-- the module ----------------------------------------------------------

    static uint32_t align_up(uint32_t v, uint32_t a) { return (v + a - 1) / a * a; }

    void decorate(uint32_t id, uint32_t dec, std::initializer_list<uint32_t> extra = {})
    {
        Words w = { id, dec };
        w.insert(w.end(), extra.begin(), extra.end());
        put(m.annots, OpDecorate, w);
    }
    void member_decorate(uint32_t st, uint32_t member, uint32_t dec, std::initializer_list<uint32_t> extra = {})
    {
        Words w = { st, member, dec };
        w.insert(w.end(), extra.begin(), extra.end());
        put(m.annots, OpMemberDecorate, w);
    }

    void gen_globals()
    {
        // 1. the uniform block
        std::vector<Var*> loose;
        bool              effect = false;
        for (Var* v : sh.globals)
        {
            if (v->storage == Storage::Uniform)
                loose.push_back(v);
            if (v->storage == Storage::EffectU || v->storage == Storage::EffectOpacity)
                effect = true;
        }
        if (effect || !loose.empty())
        {
            const uint32_t st = m.fresh();
            if (effect)
            {
                const uint32_t v4  = ty(Type{ Base::Float, 4, false });
                const uint32_t arr = m.fresh();
                // Sixteen floats -- u0..u7, or the shader's own --
                // then dil_Opacity.
                put(m.globals, OpTypeArray, { arr, v4, m.const_u32(4) });
                decorate(arr, DecArrayStride, { 16 });
                const uint32_t fl = ty(Type{ Base::Float, 1, false });
                put(m.globals, OpTypeStruct, { st, arr, fl });
                member_decorate(st, 0, DecOffset, { 0 });
                member_decorate(st, 1, DecOffset, { 64 });
                block_size = 80;
            }
            else
            {
                Words     w = { st };
                uint32_t  off = 0;
                uint32_t  idx = 0;
                for (Var* v : loose)
                {
                    const Type& t = v->type;
                    uint32_t    al = 4, size = 4;
                    if (t.mat4) { al = 16; size = 64; }
                    else if (t.n == 2) { al = 8; size = 8; }
                    else if (t.n == 3) { al = 16; size = 12; }
                    else if (t.n == 4) { al = 16; size = 16; }
                    if (t.base == Base::Bool)
                        bail(v->line, "a `uniform` cannot be a bool");
                    off = align_up(off, al);
                    w.push_back(ty(t));
                    member_decorate(st, idx, DecOffset, { off });
                    if (t.mat4)
                    {
                        member_decorate(st, idx, DecColMajor);
                        member_decorate(st, idx, DecMatrixStride, { 16 });
                    }
                    uniforms.push_back({ v->name, off, size });
                    v->member = (int)idx;
                    ++idx;
                    off += size;
                }
                block_size = align_up(off, 16);
                put(m.globals, OpTypeStruct, w);
            }
            decorate(st, DecBlock);
            block_var = m.fresh();
            put(m.globals, OpVariable, { m.pointer(SC_Uniform, st), block_var, SC_Uniform });
            decorate(block_var, DecDescriptorSet, { 0 });
            decorate(block_var, DecBinding, { stage == SpirvStage::Vertex ? 2u : 1u });
        }

        // 2. everything else
        for (Var* v : sh.globals)
        {
            switch (v->storage)
            {
            case Storage::Input:
            case Storage::Output:
            {
                const uint32_t sc = v->storage == Storage::Input ? SC_Input : SC_Output;
                v->id             = m.fresh();
                put(m.globals, OpVariable, { m.pointer(sc, ty(v->type)), v->id, sc });
                if (v->position)
                    decorate(v->id, DecBuiltIn, { BuiltInPosition });
                else
                    decorate(v->id, DecLocation, { (uint32_t)v->location });
                // SPIR-V requires Flat on an integer Fragment input (the MSL
                // emitter writes [[flat]] for the same reason; dilc review
                // pass 2, 2026-10-18).
                if (v->storage == Storage::Input && stage == SpirvStage::Fragment && !v->position &&
                    (v->type.base == Base::Int || v->type.base == Base::UInt || v->type.base == Base::Bool))
                    decorate(v->id, DecFlat);
                interface_ids.push_back(v->id);
                put(m.names, OpName, [&] { Words w = { v->id }; Words s = str_words(v->name); w.insert(w.end(), s.begin(), s.end()); return w; }());
                break;
            }
            case Storage::Sampler:
            {
                const uint32_t simg = sampled_image_type();
                v->id               = m.fresh();
                put(m.globals, OpVariable, { m.pointer(SC_UniformConstant, simg), v->id, SC_UniformConstant });
                decorate(v->id, DecDescriptorSet, { 0 });
                decorate(v->id, DecBinding, { (uint32_t)v->binding });
                break;
            }
            case Storage::Global:
                v->id = m.fresh();
                put(m.globals, OpVariable, { m.pointer(SC_Private, ty(v->type)), v->id, SC_Private });
                break;
            default:
                break;
            }
        }
    }

    // The entry point: initialises the globals and the outputs, runs main().
    void gen_entry()
    {
        main_id = m.fresh();
        begin(nullptr);
        const uint32_t entry = cur;
        for (Var* v : sh.globals)
            if (v->storage == Storage::Output)
            {
                open();
                raw(OpStore, { v->id, m.const_null(v->type) });
            }
        for (Var* v : sh.globals)
            if (v->storage == Storage::Global && v->init)
            {
                const uint32_t val = rv(*v->init);
                open();
                raw(OpStore, { v->id, val });
            }
        const uint32_t vt = m.type_void();
        emit(OpFunctionCall, vt, { sh.main->id });
        finish(main_id, vt, m.function_type(vt, {}), {}, entry, true);
    }

    bool run(std::vector<uint32_t>& out, std::string& error)
    {
        try
        {
            glsl_ext = m.fresh();
            put(m.imports, OpExtInstImport, [&] { Words w = { glsl_ext }; Words s = str_words("GLSL.std.450"); w.insert(w.end(), s.begin(), s.end()); return w; }());
            put(m.caps, OpCapability, { CapShader });
            put(m.memmodel, OpMemoryModel, { 0 /* Logical */, 1 /* GLSL450 */ });

            for (auto& f : sh.funcs)
                f->id = m.fresh();
            gen_globals();
            for (auto& f : sh.funcs)
            {
                // A prototype nothing calls (the front end refuses a call of
                // one that is never defined): nothing to write.
                if (!f->defined)
                    continue;
                gen_function(*f);
                put(m.names, OpName, [&] { Words w = { f->id }; Words s = str_words(f->name == "main" ? "dil_shader_main" : f->name); w.insert(w.end(), s.begin(), s.end()); return w; }());
            }
            gen_entry();

            Words ep = { stage == SpirvStage::Vertex ? (uint32_t)ModelVertex : (uint32_t)ModelFragment, main_id };
            const Words nm = str_words("main");
            ep.insert(ep.end(), nm.begin(), nm.end());
            ep.insert(ep.end(), interface_ids.begin(), interface_ids.end());
            put(m.entries, OpEntryPoint, ep);
            if (stage == SpirvStage::Fragment)
                put(m.modes, OpExecutionMode, { main_id, ModeOriginUpperLeft });

            out.clear();
            out.push_back(0x07230203u);
            out.push_back(0x00010000u);
            out.push_back(0);          // generator: none registered
            out.push_back(m.bound);
            out.push_back(0);
            for (const Words* w : { &m.caps, &m.imports, &m.memmodel, &m.entries, &m.modes, &m.names, &m.annots,
                                    &m.globals, &m.funcs })
                out.insert(out.end(), w->begin(), w->end());
            return true;
        }
        catch (const Failure& f)
        {
            error = f.msg;
            return false;
        }
        catch (const std::exception& x)
        {
            // An emitter bug is an error, never a crash (dilc review
            // 2026-10-19: an out_of_range ended dilc with an empty log).
            error = std::string("internal: the SPIR-V emitter failed (") + x.what() + "); please report it";
            return false;
        }
    }
};

SpirvResult translate(const std::string& glsl, bool builtin, SpirvStage stage,
                      const glsl::EffectIface* iface = nullptr)
{
    SpirvResult r;
    glsl::Options opt;
    opt.builtin       = builtin;
    opt.iface         = iface;
    ParseResult pr = glsl::parse(glsl, opt, stage == SpirvStage::Vertex);
    if (!pr.ok)
    {
        r.error = pr.error;
        return r;
    }
    Module m;
    Gen    g(m, pr.shader, stage);
    g.implicit_lod = builtin && stage == SpirvStage::Fragment;   // (a vertex stage has no implicit lookup)
    if (!g.run(r.words, r.error))
    {
        r.words.clear();
        return r;
    }
    r.ok           = true;
    r.uniforms     = g.uniforms;
    r.uniform_size = g.block_size;
    return r;
}

} // namespace

SpirvResult glsl_to_spirv(const std::string& glsl, const glsl::EffectIface* iface)
{
    return translate(glsl, false, SpirvStage::Fragment, iface);
}

SpirvResult builtin_to_spirv(const std::string& glsl, SpirvStage stage, int line_offset)
{
    SpirvResult r = translate(glsl, true, stage);
    // "line N: ..." with N reduced by the wrapper lines the caller prepended
    // (glsl::effect_vertex_prefix_lines()), so the error names the user's
    // line (dilc review pass 2, 2026-10-18).
    if (!r.ok && line_offset > 0 && r.error.compare(0, 5, "line ") == 0)
    {
        char*      end = nullptr;
        const long ln  = strtol(r.error.c_str() + 5, &end, 10);
        if (end && *end == ':' && ln > line_offset)
            r.error = "line " + std::to_string(ln - line_offset) + (r.error.c_str() + (end - r.error.c_str()));
    }
    return r;
}

} // namespace dilc
