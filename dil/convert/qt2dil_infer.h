// qt2dil - what type a QML expression has, as far as it can be read off the text.
//
// QML is untyped where DIL wants a type: `property var x`, `function f(a, b)`, `signal s(var v)`. dilc infers a
// parameter's type from the first call *in the same component*; for the rest -- a singleton's functions, a function
// only another file calls -- the types come from here: from the literal a property starts with, and from every
// call site in every file.
#pragma once

#include <map>
#include <set>
#include <string>
#include <vector>

#include "qt2dil.h"
#include "qt2dil_qml.h"

namespace qt2dil {

struct Inference
{
    // "Style.radius" -> "real": the properties of singletons (by their declared type or their literal's).
    std::map<std::string, std::string> global_props;
    // unit source -> property name -> type, for the bare names in that file's expressions
    std::map<std::string, std::map<std::string, std::string>> unit_props;
    // "Prefs.getString" or "show" -> one entry per call: the type of each argument ("" when unknown)
    std::map<std::string, std::vector<std::vector<std::string>>> calls;
    // singletons' names (original type names), for `Name.member` lookups
    std::set<std::string> globals;
    // "App.setting" -> "string": what the bridge's global functions return
    std::map<std::string, std::string> global_fns;
    // "UI.fontSize": singleton properties some file assigns (`UI.fontSize = v`)
    std::set<std::string> assigned_globals;
    // ids of StackView elements, and the unit that declares each
    std::map<std::string, std::string> stack_ids;
    // units that call `<stackId>.pop()` of a stack another file declares: unit src -> the stack's id
    mutable std::map<std::string, std::string> poppers;
    // function name -> how many units define one of that name
    std::map<std::string, int> fn_defs;
    // unit source -> the id its root element declares ("" when it has none)
    std::map<std::string, std::string> unit_root_ids;
    // the struct names given to object literals so far (a rule picks one that is not taken)
    mutable std::set<std::string> structs;

    // The DIL type of `expr` (written in the file `unit_src`): "string" | "int" | "real" | "bool" | "list<string>" |
    // "list<int>" | "list<real>" | "list<bool>" | "" when it cannot be told.
    std::string type_of(const std::string& expr, const std::string& unit_src) const;

    // The type every call of `callee` gives its `index`th argument, "" when they disagree or there is no call.
    std::string param_type(const std::string& callee, size_t index) const;
};

// Reads every unit's properties and calls.
Inference build_inference(std::vector<UnitState>& states, const Project& p);

// The type a function's `return` expressions have, "" when there is none or it is unclear.
std::string return_type_of(const UnitState& u, const QMember& fn, const Inference& inf);

} // namespace qt2dil
