// DIL compiler: C++ emission.
#pragma once

#include <string>
#include <vector>

#include "dil_ast.h"
#include "dil_sema.h"

namespace dilc {

struct EmitOptions
{
    std::string ns = "ui";        // namespace for the generated classes
    std::string header_name;      // e.g. "main_screen.dil.h", as the .cpp includes it
    std::string source_name;      // e.g. "ui/main_screen.dil", for the banner and #line
    std::string cpp_name;         // the generated .cpp's path, for the #line after a native body

    // The same catalog sema was given: what a `Request` element compiles into,
    // and which generated header the screen has to include to name it.
    const ReqCatalog* requests = nullptr;

    // ...and the queries a `Query` element compiles into.
    const QryCatalog* queries = nullptr;

    // The app's own file rather than a shipped control: its Text, TextInput,
    // TextEdit, FontMetrics and TextMetrics follow the app font.
    bool app_file = true;

    // `--em-font-sizes` (FONT_SIZES em), on an app file: the program draws
    // every size as the em (dil::font::set_em_sizes), and the
    // file says so as the program starts.
    bool em_font_sizes = false;

    // `--dyn <Name>` (dil_app DYNAMIC): the components a data-built
    // tree may name. One declared in this file gets its kind, property setters
    // and callbacks registered with dil::dyn from its .dil.cpp.
    std::vector<std::string> dyn_components;

    // `--debug-lines` (debug builds): a #line on every DIL
    // statement, binding and native block, and the .dilmap in Output::dilmap.
    // header_path is the generated header's own path, for the #line back.
    bool        debug_lines = false;
    std::string header_path;
};

struct Output
{
    std::string header;
    std::string source;
    std::string dilmap;   // --debug-lines: the generated names in DIL's terms (JSON)
};

Output emit(const File& f, const std::vector<Info>& infos, const EmitOptions& opt);

// One .dil file's share of a registry.
struct RegistryUnit
{
    std::string              header;       // "main_screen.dil.h", as the registry includes it
    std::string              source;       // the .dil path, for the table and the banner
    std::vector<std::string> components;   // in declaration order
    std::string              globals_fn;   // the file's globals table, for the preview
};

// `dilc --registry`: a table of every component in `units`, with a factory for
// each, reached through `<ns>::registry()`.
std::string emit_registry(const std::vector<RegistryUnit>& units, const std::string& ns);

// The preview's table of the globals a .dil declares, by the file's stem
// (`my-theme` of my-theme.dil): one name, made the same way where the file's
// own code defines it and where the registry calls it.
std::string globals_table_name(const std::string& stem);

// `dilc --dyn-primitives`: the runtime primitives a data-built tree may name,
// their properties and setters, registered with dil::dyn.
std::string emit_dyn_primitives();

// `dilc --schema`: the JSON Schema of the documents dil::dyn::build() reads --
// the primitives from the same tables, and the opted-in components by name.
std::string emit_dyn_schema(const std::vector<std::string>& components);

} // namespace dilc
