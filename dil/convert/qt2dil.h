// qt2dil - converts a Qt6/CMake/QML app into a DIL project.
//
// Shared declarations: text helpers, the conversion report, the options.
#pragma once

#include <filesystem>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace qt2dil {

namespace fs = std::filesystem;

//-----------------------------------------------------------------------------
// Text and files
//-----------------------------------------------------------------------------

// The whole file, with a UTF-8 byte order mark removed; false when unreadable.
bool read_text(const fs::path& p, std::string& out);

// Writes the file (creating its directory), byte for byte. False on failure.
bool write_text(const fs::path& p, const std::string& content);
// The Qt app's spellings as DIL names them (Dil.x, dTr, dil_Opacity ...), for the
// .dil and C++ a conversion writes: the rules work on the source as Qt spells it.
std::string dil_names(const std::string& text);

// Copies a file, creating the destination's directory.
bool copy_file_to(const fs::path& from, const fs::path& to);

std::string              trim(const std::string& s);
std::string              lower(const std::string& s);
bool                     starts_with(const std::string& s, const std::string& p);
bool                     ends_with(const std::string& s, const std::string& p);
std::vector<std::string> split_lines(const std::string& s);
std::vector<std::string> split(const std::string& s, char sep);
std::string              join(const std::vector<std::string>& v, const std::string& sep);
std::string              replace_all(std::string s, const std::string& from, const std::string& to);

// "SettingsScreen" -> "settings_screen", "QMLHelper" -> "qml_helper".
std::string snake_case(const std::string& camel);

// "settings_screen" / "settings-screen" -> "SettingsScreen".
std::string pascal_case(const std::string& s);

// Forward slashes, no `..` runs: the spelling every report and CMake line uses.
std::string gen(const fs::path& p);

// `p` relative to `base`, as forward slashes; the absolute path when they are on
// different drives.
std::string rel_to(const fs::path& p, const fs::path& base);

// A C++/JSON-safe quoted string.
std::string json_quote(const std::string& s);

// The text of qt2dil_compat.h (qt2dil_compat.cpp), for a project whose log lines carry `tag`.
std::string compat_header(const std::string& tag);
std::string compat_sql_header();

//-----------------------------------------------------------------------------
// The report
//-----------------------------------------------------------------------------

// One thing the reader of the converted app has to know about. A TODO has an
// id, which is the number in the `// TODO(qt2dil:NNN)` comment at its site.
struct Entry
{
    int         id   = 0;
    std::string kind;       // "todo" | "gap" | "bydesign" | "flag" | "note" | "module"
    std::string tier;       // "A" | "B" | "C"
    std::string rule;       // the transform rule or check that raised it
    std::string file;       // source file, relative to the input directory
    int         line = 0;
    std::string msg;
    std::string snippet;    // the source text that was replaced, shortened
};

// What became of one source file.
struct FileRec
{
    std::string src;        // relative to the input directory
    std::string dst;        // relative to the output directory ("" when not converted)
    std::string kind;       // "qml" | "singleton" | "js" | "header" | "source" | "qrc" | "asset" | ...
    int         lines        = 0;
    int         elements     = 0;   // QML elements seen
    int         elements_ok  = 0;   // ...that came out as written
    int         members      = 0;   // properties, bindings, handlers, functions seen
    int         members_ok   = 0;
    int         todos        = 0;
    double      structure    = -1;  // element-sequence similarity of the .qml and the .dil (1.0 = the same), -1 when not measured
    int         flags        = 0;   // C++ sites rewritten with a flag
    int         rewrites     = 0;   // C++ sites rewritten without one
};

// A Qt module the project uses, and what DIL has for it.
struct ModuleRec
{
    std::string qt;         // "Network"
    std::string dil;        // "dil::net" or "" when there is none
    std::string note;
    bool        covered = false;
};

class Report
{
public:
    // Registers a TODO and returns its number.
    int todo(const std::string& tier, const std::string& rule, const std::string& file, int line,
             const std::string& msg, const std::string& snippet = "");

    // A DIL gap: something DIL lacks. Counted and grouped by (category, name);
    // also a TODO at the site, whose id this returns.
    int gap(const std::string& category, const std::string& name, const std::string& context,
            const std::string& file, int line, const std::string& msg,
            const std::string& snippet = "");

    // A non-numbered note (a rename, an advisory).
    void note(const std::string& rule, const std::string& file, int line, const std::string& msg);

    // One line in the rewrite log (C++ token rewrites).
    void rewrite(const std::string& file, int line, const std::string& what);

    FileRec& file(const std::string& src);
    void     module(const ModuleRec& m) { modules_.push_back(m); }

    const std::vector<Entry>& entries() const { return entries_; }
    int                       todo_count() const;

    // CONVERSION.md and conversion.json.
    std::string markdown(const std::string& app, const std::string& in_dir) const;
    std::string json(const std::string& app, const std::string& in_dir) const;

    // Whole-run counters for the summary line.
    struct Totals
    {
        int files = 0, elements = 0, elements_ok = 0, members = 0, members_ok = 0, todos = 0,
            flags = 0, rewrites = 0, gaps = 0;
    };
    Totals totals() const;

    // The summary the driver prints.
    std::string summary() const;

private:
    int                                   next_id_ = 1;
    std::vector<Entry>                    entries_;
    std::vector<FileRec>                  files_;
    std::vector<ModuleRec>                modules_;
    std::vector<std::string>              rewrite_log_;
    std::map<std::string, std::set<int>>  gap_sites_;   // "category\tname" -> entry ids
};

//-----------------------------------------------------------------------------
// Options
//-----------------------------------------------------------------------------

struct Options
{
    fs::path    in_dir;
    fs::path    out_dir;
    bool        cpp_rewrite = true;      // --cpp rewrite | report
    std::string style       = "material2";
    bool        report_md   = true;
    bool        report_json = true;
    fs::path    controls;                // empty: the dil/controls this tool was built from
    fs::path    dil_root;                // empty: the dil/ this tool was built from
    bool        quiet       = false;
    bool        no_gate     = false;     // --no-gate: skip the must-compile gate (debugging)
    bool        verbose     = false;     // -v: progress on stderr
    bool        dump_surface = false;    // --dump-surface: print the C++ class surfaces and stop
};

// The pipeline's stages, called by main in this order; each adds to the report.
struct Project;   // qt2dil_project.h

} // namespace qt2dil
