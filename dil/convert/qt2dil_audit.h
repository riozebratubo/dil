// qt2dil - what DIL does and does not have, asked of dilc itself.
//
// The schema is dilc's own (--dump-schema called in process, plus the controls it ships): every
// element, property and handler a QML file uses can be compared with it without compiling the
// file. A miss is classified: a rule exists for it, DIL lacks it (a parity candidate), or it is
// one of chapter 13's "not there" constructs.
#pragma once

#include <string>

#include "qt2dil.h"

namespace qt2dil {

struct Classified
{
    std::string category = "todo";   // "todo" | "gap" | "bydesign"
    std::string rule     = "gate";   // the report's rule / gap category
    std::string name;                // the gap's name, for grouping
};

// Reads what dilc refused (a gate diagnostic) and says what kind of thing it is.
Classified classify_diag(const std::string& msg);

} // namespace qt2dil
