// DIL compiler: a regular expression written literally, as C++.
#pragma once

#include <string>

#include "dil/runtime/dil_regex.h"

namespace dilc {

// The matcher of `p` as C++ functions: `<name>run_`, the backtracking machine
// specialised to this one pattern, and `<name>`, a dil::re::MatchFn. Each
// instruction is a case of a switch with its characters and ranges written in,
// so the device runs this pattern and carries no parser for it.
std::string regex_cxx(const dil::re::Program& p, const std::string& name);

} // namespace dilc
