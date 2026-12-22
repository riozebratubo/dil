// qt2dil - a reader for the subset of CMake that Qt apps are written in.
//
// CMake is read, not evaluated: the standard shapes (qt_add_executable,
// qt_add_qml_module, target_sources, set()/${VAR}, find_package(Qt6 COMPONENTS),
// list(APPEND), if/else on things it can know) are understood; anything else is
// noted in `unknown` and never guessed. Conditions are decided for an Android
// target (ANDROID true, WIN32/APPLE/IOS false) and a condition it cannot decide
// takes both branches.
#pragma once

#include <map>
#include <set>
#include <string>
#include <vector>

#include "qt2dil.h"

namespace qt2dil {

struct CmakeArg
{
    std::string text;
    bool        quoted = false;
};

struct CmakeCommand
{
    std::string           name;     // lower-cased
    std::vector<CmakeArg> args;
    int                   line = 0;
};

// Tokenizes CMake text into commands (comments dropped).
std::vector<CmakeCommand> parse_cmake(const std::string& text);

// What a CMake tree says about a Qt app.
struct CmakeInfo
{
    std::string name;                    // project()
    std::string version;
    std::string description;
    std::string exe_target;              // qt_add_executable / add_executable
    std::string qml_uri, qml_version;    // qt_add_qml_module

    std::vector<std::string> qt_components;   // Quick, Sql, Network...: find_package + Qt6:: links
    std::vector<std::string> sources;         // .cpp/.h/.hpp/.cc listed for the target, in order
    std::vector<std::string> qml_files;       // QML_FILES, in order
    std::vector<std::string> qml_resources;   // RESOURCES of qt_add_qml_module
    std::vector<std::string> qrc_files;       // .qrc listed anywhere
    std::vector<std::string> ts_files;        // TS_FILES of qt_add_translations
    std::set<std::string>    singletons;      // QT_QML_SINGLETON_TYPE TRUE, as listed (qml/UI.qml)
    std::vector<std::string> include_dirs;
    std::vector<std::string> subdirs;         // add_subdirectory
    std::vector<std::string> link_libs;       // everything target_link_libraries named
    std::vector<std::string> defines;         // target_compile_definitions, "NAME=value" as written
    std::string              android_pkg_dir; // QT_ANDROID_PACKAGE_SOURCE_DIR
    std::map<std::string, std::string> vars;  // the variables as they ended up

    // Sources that only a platform other than Android lists: left out, and said.
    std::vector<std::string> skipped_platform;

    std::vector<std::string> unknown;         // commands it did not understand: "file:line name"
};

// Reads <dir>/CMakeLists.txt and what it includes or adds as subdirectories
// inside `root`. `ok` is false when there is no CMakeLists.txt.
CmakeInfo read_cmake(const fs::path& root, bool& ok);

} // namespace qt2dil
