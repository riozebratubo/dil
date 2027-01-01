// dil_cxx_names.h -- the names generated C++ cannot use, in one place.
//
// Every front end (.dil sema, .qry, .req, .nav, shaders) writes user-chosen
// names into C++ and has to refuse the ones C++ keeps for itself. They used to
// carry their own hand-copied keyword lists, which drifted (two of them had no
// C++20 words). This header is the one list; a front end that needs more names
// reserved (its own generated members) keeps those beside its check.
#pragma once

#include <cstring>
#include <string>

namespace dil {
namespace cxx {

// C++'s keywords and alternative tokens, C++20 included: an app may compile the
// generated code under a newer standard than the one dilc targets.
inline bool is_keyword(const std::string& n)
{
    static const char* const kWords[] = {
        "alignas", "alignof", "and", "and_eq", "asm", "auto", "bitand", "bitor", "bool",
        "break", "case", "catch", "char", "char16_t", "char32_t", "char8_t", "class",
        "co_await", "co_return", "co_yield", "compl", "concept", "const", "const_cast",
        "consteval", "constexpr", "constinit", "continue", "decltype", "default", "delete",
        "do", "double", "dynamic_cast", "else", "enum", "explicit", "export", "extern",
        "false", "float", "for", "friend", "goto", "if", "inline", "int", "long", "mutable",
        "namespace", "new", "noexcept", "not", "not_eq", "nullptr", "operator", "or", "or_eq",
        "private", "protected", "public", "register", "reinterpret_cast", "requires",
        "return", "short", "signed", "sizeof", "static", "static_assert", "static_cast",
        "struct", "switch", "template", "this", "thread_local", "throw", "true", "try",
        "typedef", "typeid", "typename", "union", "unsigned", "using", "virtual", "void",
        "volatile", "wchar_t", "while", "xor", "xor_eq",
    };
    for (const char* w : kWords)
        if (n == w)
            return true;
    return false;
}

// The macros of the C library's headers, which every generated file includes
// one way or another: a member or a type of one of these names is rewritten by
// the preprocessor before C++ reads it (`int NULL() const`, `int errno_`'s
// getter). Not guarded the way the Windows words below are: the generated code
// and a native { } block use them as what they are.
inline bool is_c_macro(const std::string& n)
{
    static const char* const kWords[] = {
        "NULL", "EOF", "errno", "assert", "stdin", "stdout", "stderr", "offsetof",
        "va_start", "va_arg", "va_end", "va_copy", "setjmp", "BUFSIZ", "FILENAME_MAX",
        "SEEK_SET", "SEEK_CUR", "SEEK_END", "RAND_MAX", "EXIT_SUCCESS", "EXIT_FAILURE",
        "CHAR_BIT", "CHAR_MAX", "CHAR_MIN", "INT_MAX", "INT_MIN", "UINT_MAX", "LONG_MAX",
        "LONG_MIN", "ULONG_MAX", "SIZE_MAX", "INT32_MAX", "INT32_MIN", "UINT32_MAX",
        "INT64_MAX", "INT64_MIN", "UINT64_MAX", "FLT_MAX", "FLT_MIN", "FLT_EPSILON",
        "DBL_MAX", "DBL_MIN", "DBL_EPSILON", "NAN", "INFINITY", "HUGE_VAL", "M_PI", "M_E",
    };
    for (const char* w : kWords)
        if (n == w)
            return true;
    return false;
}

// The types of <cstddef> and <cstdint>, which the generated C++ writes without
// a namespace: a member or a type of one of these names hides it from
// everything declared after it (`uint32_t seen_x_` in a class with a property
// called uint32_t).
inline bool is_std_typedef(const std::string& n)
{
    static const char* const kWords[] = {
        "size_t", "ptrdiff_t", "nullptr_t", "max_align_t", "int8_t", "int16_t", "int32_t",
        "int64_t", "uint8_t", "uint16_t", "uint32_t", "uint64_t", "intptr_t", "uintptr_t",
        "intmax_t", "uintmax_t",
    };
    for (const char* w : kWords)
        if (n == w)
            return true;
    return false;
}

// What GCC and Clang define to 1 on their own under -std=gnu++NN, which is what
// CMake passes for cxx_std_17 on Linux and Android: `property bool linux` was
// `bool 1() const` there. The .dil emitter guards these as it does the Windows
// words below; a front end with no such guard refuses them (why_reserved).
inline bool is_gnu_platform_macro(const std::string& n)
{
    return n == "linux" || n == "unix" || n == "i386";
}

// Why a front end that writes `n` into C++ as it is, with no guard, cannot:
// "a C++ keyword" and the like, to follow "it is " or "and " in its message;
// null when it can.
inline const char* why_reserved(const std::string& n)
{
    if (is_keyword(n))
        return "a C++ keyword";
    if (is_c_macro(n))
        return "a macro of the C headers";
    if (is_std_typedef(n))
        return "a type the generated C++ uses";
    if (is_gnu_platform_macro(n))
        return "a macro GCC and Clang define on Linux";
    return nullptr;
}

// Object-like and function-like macros <windows.h> (and the headers it pulls
// in) define over plain lowercase or common words. A generated header that
// declares one of these names guards itself with push_macro / #undef /
// pop_macro, so the name stays usable in DIL whatever the app includes first.
// (And the three GCC and Clang define on Linux: see is_gnu_platform_macro.)
inline bool is_windows_macro(const std::string& n)
{
    if (is_gnu_platform_macro(n))
        return true;
    static const char* const kWords[] = {
        "min", "max", "near", "far", "small", "interface", "pascal", "cdecl", "FAR", "NEAR",
        "IN", "OUT", "OPTIONAL", "ERROR", "DELETE", "CONST", "VOID", "TRUE", "FALSE",
        "CALLBACK", "WINAPI", "PASCAL", "CDECL", "INFINITE", "DOMAIN", "OVERFLOW", "UNDERFLOW",
        "TRANSPARENT", "OPAQUE", "RGB", "GetObject", "SendMessage", "PostMessage", "LoadImage",
        "CreateWindow", "DrawText", "GetMessage", "LoadString", "CreateFont", "MessageBox",
        "GetClassName", "GetUserName", "CopyFile", "DeleteFile", "MoveFile", "FindText",
        "ReplaceText", "Yield", "hyper",
    };
    for (const char* w : kWords)
        if (n == w)
            return true;
    return false;
}

}  // namespace cxx
}  // namespace dil
