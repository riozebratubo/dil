// qt2dil - the C++ bridge generator (Q5, Q7): what QML reached on the C++ side, declared in DIL.
//
// The class surfaces (qt2dil_cxx) say which objects the QML touches -- context properties,
// singletons, registered types -- and what they offer: properties, invokables, signals, enums.
// This writes ui/globals.dil (a `global` per singleton, `native object`s for registered types,
// `struct`s for value types, `Model`s for list models) and src/qt2dil_bridge.{h,cpp}, the glue that
// republishes the C++ values into the globals when their NOTIFY signals fire.
#pragma once

#include <iosfwd>
#include <map>
#include <string>
#include <vector>

#include "qt2dil.h"
#include "qt2dil_project.h"

namespace qt2dil {

struct BridgeResult
{
    std::string                         dil_file;        // "ui/globals.dil", or "" when nothing was bridged
    std::vector<std::string>            extra_dil_files; // one file per native element, relative to the output
    std::map<std::string, std::string>  extern_types;    // every name declared there -> dil_file
    std::vector<std::string>            glue_files;      // src/qt2dil_bridge.cpp (and .h), relative to the output
    std::vector<std::string>            main_includes;   // for main.cpp
    std::vector<std::string>            main_setup;      // statements for main.cpp, before the root runs
    // The bridged globals' property setters: global name -> property name -> setter function name
    // (what `App.useFolders = x` in the QML becomes: `App.setUseFolders(x)`).
    std::map<std::string, std::map<std::string, std::string>> setters;
    // The class each bridged name stands for, for the rewriter.
    std::map<std::string, std::string>  class_of;
    // A name the QML used for a context property or singleton that the bridge spells another way, because an
    // `id:` of that name somewhere in the QML would otherwise win over it: QML name -> the global's name.
    std::map<std::string, std::string>  renames;
};

// Parses every C++ file of the project into p.surfaces; a file the parser lost its place in is
// noted in the report.
void load_surfaces(Project& p, Report& rep);

// A readable listing of every class surface found: what --dump-surface prints.
void dump_surfaces(const Project& p, std::ostream& out);

// Finds what the QML reaches on the C++ side and writes its DIL declarations and the glue.
BridgeResult generate_bridge(Project& p, const Options& opt, Report& rep);

} // namespace qt2dil
