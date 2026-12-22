#pragma once

// `dilc --dump-load`: the loaded, merged File as text (dil_dump_load.cpp).
// `dilc --dump-sema`: after it, what sema's checker decided.

#include "dil_ast.h"

#include <iosfwd>
#include <vector>

namespace dilc
{
struct Info;

void dump_load(const File& file, std::ostream& out);
void dump_sema(const File& file, const std::vector<Info>& infos, std::ostream& out);
}
