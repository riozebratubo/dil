// qt2dil - the project reader and the DIL skeleton writer (Q2).
#pragma once

#include <map>
#include <set>
#include <string>
#include <vector>

#include "qt2dil.h"
#include "qt2dil_cmake.h"
#include "qt2dil_cxx.h"

namespace qt2dil {

// One <file> of a .qrc.
struct QrcEntry
{
    std::string qrc;        // the .qrc, relative to the input directory
    std::string prefix;     // "/assets"
    std::string alias;      // as written, may be empty
    std::string file;       // the file, relative to the input directory
    std::string res_path;   // the path the program asks for: "/assets/opensans.ttf" (no scheme)
    bool        exists = false;
};

// What main() does, as far as qt2dil recognizes it.
struct MainInfo
{
    bool        found = false;
    std::string path;                 // relative to the input directory
    std::string app_class;            // QGuiApplication, QApplication...
    std::string app_name, display_name, org_name, org_domain, version_expr;
    std::string engine_var;
    std::string root_uri, root_type;  // loadFromModule("uri", "Main")
    std::string root_url;             // load(QUrl("qrc:/Main.qml")): the url as written
    std::vector<std::string> fonts;   // addApplicationFont paths as written
    std::vector<std::string> envs;    // qputenv("NAME", ...) names
    std::string font_set;             // app.setFont(...) expression, "" when none
    // Statements that matter and that qt2dil does not carry over: each becomes a TODO in main.cpp.
    struct Stmt { std::string text; int line = 0; };
    std::vector<Stmt> unhandled;
};

// One QML (or JS) file the project converts.
struct QmlUnit
{
    std::string src;            // relative to the input directory
    std::string type;           // the name the converted component or global has
    std::string orig_type;      // the file's stem
    bool        singleton = false;
    bool        js        = false;
    std::string dst;            // relative to the output directory: "ui/main.dil"
};

struct Project
{
    fs::path    in_dir;
    CmakeInfo   cmake;
    bool        cmake_ok = false;

    std::string name;           // project name, as a C identifier-ish
    std::string display_name;
    std::string version;
    std::string app_id;         // the Qt app's id (APP_ID) or ""
    std::string org;
    std::string description;

    std::vector<QmlUnit>        units;
    std::string                 root_type;      // the type main() loads
    std::vector<QrcEntry>       qrc;
    std::vector<std::string>    cpp_files;      // .cpp/.h of the app, rel, include-closed
    std::vector<std::string>    ts_files;
    MainInfo                    main;

    std::vector<CFileSurface>   surfaces;       // parsed lazily by the C++ stages

    std::set<std::string>       components;     // Qt modules found
    std::set<std::string>       qml_ids;        // every `id:` any QML file declares (collect_qml_ids)
    // What the bridge declared: "App.setting" -> "string" (a function's return type), "App.themePresetIndex" -> "int"
    std::map<std::string, std::string> bridge_types;
    std::vector<std::string>    external_dirs;  // vendored CMake subprojects

    const QmlUnit* unit_by_type(const std::string& type) const;
    const QmlUnit* unit_by_src(const std::string& src) const;
};

// Reads the Qt project at opt.in_dir: CMake, .qrc, main.cpp, the file lists. Notes everything
// it could not follow in the report.
Project read_project(const Options& opt, Report& rep);

// Maps a Qt module to what DIL has, into the report; returns the dil_app() keywords the module
// list asks for ("SQL", "PDFIUM"...).
std::vector<std::string> report_modules(const Project& p, Report& rep);

// Parses a .qrc.
std::vector<QrcEntry> read_qrc(const fs::path& in_dir, const std::string& qrc_rel);

// Resolves a QML resource reference ("qrc:/a/b.png", ":/a/b.png", "../img/b.png" from `from_src`) to a
// file the project has, as a path relative to the input directory; "" when it names none.
std::string resolve_resource(const Project& p, const std::string& ref, const std::string& from_src);

// Writes CMakeLists.txt, main.cpp, the manifests and res/ into opt.out_dir. `dil_files` are the
// converted .dil files, relative to the output directory, the root component's first;
// `cpp_files` the converted C++ sources, relative to the output directory.
struct SkeletonInput
{
    std::vector<std::string> dil_files;
    std::vector<std::string> cpp_files;      // .cpp only
    std::vector<std::string> fonts;          // relative to the output directory
    std::string              root_component; // the type main() runs
    std::string              root_file_stem; // "main"
    std::vector<std::string> main_includes;  // extra includes for main.cpp
    std::vector<std::string> main_setup;     // statements to run before app.run<>()
    std::vector<std::string> req_files, qry_files;
    bool                     sql = false;
    bool                     regex = false;
    bool                     pdfium = false;
    bool                     audio = false;          // QtMultimedia: AUDIO
    std::vector<std::string> include_dirs;   // relative to the output directory
    std::vector<std::string> icons;          // directories of run-time-named pictures, relative to the output
    std::vector<std::string> defines;
};
void write_skeleton(const Project& p, const Options& opt, const SkeletonInput& in, Report& rep);

} // namespace qt2dil
