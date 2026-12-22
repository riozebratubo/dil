// qt2dil - the QML transform catalog: named, testable rules.
//
// Each rule reads the scanned tree of one file and adds text edits (rewrites) or stubs
// (constructs it knows DIL cannot take). The order is the order of the catalog.
#pragma once

#include <vector>

#include "qt2dil_qml.h"

namespace qt2dil {

struct Rule
{
    const char* name;      // "file-as-type"
    const char* tier;      // "A" automatic, "B" with flags, "C" report only
    const char* doc;       // what it does, one line
    void      (*run)(RuleCtx&);
};

const std::vector<Rule>& rule_catalog();

// The type a token spelled `Foo` means after renaming (a component that took a built-in's name
// was renamed): "" when it names no unit.
std::string renamed_type(const RuleCtx& c, const std::string& name);

} // namespace qt2dil
