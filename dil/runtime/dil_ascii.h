// DIL - ASCII case, without the C runtime's locale.
//
// tolower(), toupper() and _stricmp() are locale-aware: one call anywhere in a
// program linked with the static C runtime brings in its locale machinery
// (LCMapString and the locale-name tables, some 50 KB on Windows). Everything
// DIL folds the case of is ASCII by its nature -- a font's file name, a
// language tag, a key's name, a MIME type, a GUID -- so it says so, here.
#pragma once

namespace dil {
namespace ascii {

inline int lower(int c) { return c >= 'A' && c <= 'Z' ? c + ('a' - 'A') : c; }
inline int upper(int c) { return c >= 'a' && c <= 'z' ? c - ('a' - 'A') : c; }

// Whether two strings are the same but for the case of their ASCII letters.
inline bool equal_nocase(const char* a, const char* b)
{
    for (; *a && *b; ++a, ++b)
        if (lower((unsigned char)*a) != lower((unsigned char)*b))
            return false;
    return *a == *b;
}

} // namespace ascii
} // namespace dil
