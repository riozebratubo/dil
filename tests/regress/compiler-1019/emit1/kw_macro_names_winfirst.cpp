// emit1: a Windows app's main.cpp commonly includes <windows.h> before the
// generated headers. The generated getters `int min() const`, `int max() const`,
// `int near() const`, `int far() const`, `int interface() const` then meet
// windef.h/objbase.h macros. Compile with:
//   cl /std:c++17 /permissive- /EHsc /c /I<root> /I<out of kw_macro_names> kw_macro_names_winfirst.cpp
#include <windows.h>
#include "kw_macro_names.dil.h"

int probe_min(const ui::Case& c) { return c.min() + c.max() + c.near() + c.far(); }
