// qt2dil - the C++ body rewriter (Q6): Qt's types, macros, signals and methods, token by token.
//
// Conservative and logged. A rewrite is made only where the tokens say exactly what it is (QString ->
// std::string, `emit s(a)` -> `s(a)`, `x.toInt()` -> `qt2dil::to_int(x)`, a connect() of a signal and a slot);
// every Qt name that is left over -- a class with no counterpart, a Qt:: constant -- gets a numbered TODO at its
// line. The methods become free functions in qt2dil_compat.h that pick their implementation from the
// argument's real C++ type, so the rewriter needs no type information.
#pragma once

#include <string>
#include <vector>

#include "qt2dil.h"
#include "qt2dil_project.h"

namespace qt2dil {

struct CxxResult
{
    std::vector<std::string> sources;    // the converted .cpp files, relative to the output directory
    std::vector<std::string> headers;
    bool                     uses_sql = false;    // some file includes qt2dil_compat_sql.h: write it
};

// Writes the C++ of the project into opt.out_dir, at the same relative paths. With opt.cpp_rewrite off (the
// `--cpp report` mode) the files are copied as written and only audited.
CxxResult convert_cxx(Project& p, const Options& opt, Report& rep);

} // namespace qt2dil
