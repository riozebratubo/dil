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

// Object-like and function-like macros <windows.h> (and the headers it pulls
// in) define over plain lowercase or common words. A generated header that
// declares one of these names guards itself with push_macro / #undef /
// pop_macro, so the name stays usable in DIL whatever the app includes first.
inline bool is_windows_macro(const std::string& n)
{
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
