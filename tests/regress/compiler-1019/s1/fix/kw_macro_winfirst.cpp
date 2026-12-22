// s1 fix (E1-11): <windows.h> first, then a generated header that declares
// min/max/near/far/interface... The header puts the macros aside around
// itself (push_macro/#undef/pop_macro), so it compiles; code after it that
// calls one of those names writes it parenthesised, as with std::min under
// windows.h. Compile (from a vcvars64 prompt):
//   cl /nologo /std:c++17 /permissive- /EHsc /c /I. /I<probe out> kw_macro_winfirst.cpp
#include <windows.h>
#include "kw_macro_names.dil.h"

// (near and far are empty macros: not callable by name after the header.)
int probe_min(const ui::Case& c) { return (c.min)() + (c.max)(); }
