// qt2dil - the QML pass: scan, transform (the rule catalog), emit, gate.
#pragma once

#include <functional>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "qt2dil.h"
#include "qt2dil_project.h"
#include "qt2dil_scan.h"

namespace qt2dil {

//-----------------------------------------------------------------------------
// The gate: dilc's own loader, parser and sema, run in this process on an emitted file
//-----------------------------------------------------------------------------

struct GateDiag
{
    std::string file;       // the file the error is in, as the loader spelled it ("" = the checked file)
    int         line = 0;   // 1-based, in that file
    int         col  = 0;
    std::string msg;
};

// Loads `file` with everything it imports (controls included) and analyzes it, collecting what dilc
// would refuse. Returns true when it would accept the file.
bool gate_check(const fs::path& file, std::vector<GateDiag>& diags);

//-----------------------------------------------------------------------------
// A stub: the place a construct stood that could not be converted
//-----------------------------------------------------------------------------

struct Stub
{
    size_t      b = 0, e = 0;   // range in the original text
    int         id = 0;         // the TODO number
    std::string reason;
};

//-----------------------------------------------------------------------------
// What a rule sees
//-----------------------------------------------------------------------------

struct UnitState
{
    const QmlUnit*      unit = nullptr;
    QFile               sf;
    std::vector<Edit>   rule_edits;
    std::vector<Stub>   stubs;
    std::set<std::string> needs;       // types of other units this one refers to
    std::string         header;        // what precedes the body
    std::string         text;          // rendered
    std::vector<Seg>    map;
    bool                whole_stub = false;
    bool                scan_failed = false;
    std::string         body_override; // set when the whole file is a stub
    std::vector<std::string> extra_decls;   // declarations rules add ahead of the component (structs, enums)
    std::vector<std::pair<std::string, std::string>> assets;   // a file of the Qt project -> where it goes in the output
    std::set<std::string> icon_dirs;       // directories (relative to the output) of pictures the QML names while running
};

struct Inference;

struct RuleCtx
{
    const Project&   p;
    const Options&   opt;
    Report&          rep;
    UnitState&       u;
    const std::map<std::string, const QmlUnit*>& by_type;   // original type name -> unit
    const std::map<std::string, std::string>&    extern_types;   // a type declared by another stage -> its .dil
    const std::map<std::string, std::string>&    renames;        // a context property's QML name -> the global's name
    const Inference&                             inf;            // what the types of expressions and parameters are

    QFile&           sf() { return u.sf; }
    const std::string& src() const { return u.unit->src; }

    void edit(size_t b, size_t e, const std::string& text, const std::string& rule, int prio = 0)
    {
        Edit x;
        x.b    = b;
        x.e    = e;
        x.text = text;
        x.rule = rule;
        x.prio = prio;
        u.rule_edits.push_back(x);
    }
    // The text of the original at [b, e).
    std::string text(size_t b, size_t e) const { return u.sf.text.substr(b, e - b); }

    // Marks the member (or element) holding offset `off` as not converted. `category` is "todo",
    // "bydesign" (a chapter-13 construct) or "gap" (DIL lacks it: grouped in the report under
    // `name`). Returns the TODO id, 0 when `off` is in no member.
    int stub_at(size_t off, const std::string& category, const std::string& rule, const std::string& name,
                const std::string& msg);

    // A note in the report, once.
    void note(const std::string& rule, int line, const std::string& msg) { rep.note(rule, src(), line, msg); }
};

//-----------------------------------------------------------------------------
// Tree helpers
//-----------------------------------------------------------------------------

// The id of an element: its `id:` member's name, "" when none.
std::string element_id(const QElement& e);

// Calls `fn` on every element of the tree (root first, nested ones included).
void for_each_element(QElement& root, const std::function<void(QElement&, QElement* parent, QMember* in)>& fn);

// Calls `fn` on every member of every element.
void for_each_member(QElement& root, const std::function<void(QMember&, QElement& owner)>& fn);

// The innermost member whose range holds `off`; `owner` is the element it is in. Null when none.
QMember* find_member(QElement& root, size_t off, QElement** owner);

//-----------------------------------------------------------------------------
// The pass
//-----------------------------------------------------------------------------

struct QmlResult
{
    std::vector<std::string> dil_files;     // relative to the output directory, the root component's first
    std::vector<std::string> assets;        // copied into the output, relative to it
    std::vector<std::string> fonts;         // relative to the output
    std::vector<std::string> icon_dirs;     // for ICONS in CMakeLists.txt
};

// Converts every QML unit of the project into <out>/ui/*.dil, runs the gate (with TODO stubs) and
// reports. `extern_types` are the names (globals, native elements) other stages declared in .dil
// files of their own, mapped to those files (relative to the output directory): the QML refers to
// them and imports them.
QmlResult convert_qml(Project& p, const Options& opt, Report& rep,
                      const std::map<std::string, std::string>& extern_types,
                      const std::map<std::string, std::string>& renames);

// Fills p.qml_ids with every `id:` the QML files declare (the bridge avoids globals of those names).
void collect_qml_ids(Project& p);

} // namespace qt2dil
