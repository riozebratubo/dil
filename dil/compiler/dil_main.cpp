// dilc - the DIL compiler.
//
//   dilc <input.dil> -o <dir> [--namespace <ns>] [--emit-to <dir>]
//                              [--max-layout-passes <n>]
//   dilc <input.req> -o <dir> [--namespace <ns>] [--emit-to <dir>]
//   dilc <input.dil> -o <dir> --requests <api.req> [--request-namespace <ns>]
//   dilc --dump-req <input.req>
//   dilc <input.qry> -o <dir> [--namespace <ns>] [--emit-to <dir>] [--with <other.qry>]...
//                             [--sqlite bundled|android]
//   dilc --dump-qry <input.qry> [--with <other.qry>]...
//   dilc --registry <out.cpp> <input.dil>... [--namespace <ns>]
//   dilc <input.nav> -o <dir> [--namespace <ns>] [--links <a,b>]
//   dilc <input.dil> -o <dir> --routes <app.nav>...
//
// An input named .req goes through the other front end -- the requests an app
// declares, compiled into a class each with a static descriptor -- and writes
// <dir>/<stem>.req.h and <dir>/<stem>.req.cpp. A .qry is the third: the queries
// an app runs over dil::sql, checked against a schema dilc builds in its own
// SQLite, and written to <dir>/<stem>.qry.h and <dir>/<stem>.qry.cpp.
// Everything else here is about .dil.
//
// The first form reads one .dil file and writes <dir>/<stem>.dil.h and
// <dir>/<stem>.dil.cpp. The second writes a table of every component the given
// files declare, for a host that creates components by name without knowing
// their C++ types; it includes each file's <stem>.dil.h, so those must be on
// the include path wherever it is compiled.
//
// Output files are only rewritten when their content actually changes, so a
// no-op run does not force the whole app to relink.

#include <algorithm>
#include "dil_msl.h"
#include "dil_spirv.h"
#include <cstdio>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>
#include <fstream>
#include <iostream>
#include <map>
#include <memory>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#ifdef _WIN32
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  ifndef NOMINMAX
#    define NOMINMAX
#  endif
#  include <windows.h>   // the multi-input --lint re-exec (CreateProcessW)
#else
#include <sys/wait.h>   // decoding std::system()'s wait status for --lint
#include <unistd.h>     // getpid, for a per-process temp name
#endif
#include <chrono>
#include <thread>

#include "dil/dil_version.h"
#include "dil/runtime/dil_plural_rules.h"   // the plural families, to recognise a .po's

#include "dil_ast.h"
#include "dil_dump_load.h"
#include "dil_cxx_literal.h"
#include "dil_emit.h"
#include "dil_font_subset.h"
#include "dil_inherit.h"
#include "dil_loader.h"
#include "dil_lsp.h"
#include "dil_format.h"
#include "dil_lint.h"
#include "dil_lexer.h"
#include "dil_nav.h"
#include "dil_parser.h"
#include "dil_qry_ast.h"
#include "dil_req_ast.h"
#include "dil_sema.h"
#include "dil_stack.h"
#include "dil_svg.h"

namespace fs = std::filesystem;

// Defined below, outside the anonymous namespace; write_pot() calls it too.
bool add_routes(const std::vector<std::string>& files, dilc::File& file, dilc::Diags& diags,
                dilc::NavCatalog& cat, const fs::path& self);

namespace {

// The one page dilc prints about itself: on stdout for -h/--help, which exits
// 0, and on stderr for a command line it refuses, which exits 2 (dilc review
// pass 2, 2026-10-18).
int usage(bool help = false)
{
    (help ? std::cout : std::cerr) <<
        "dilc " DIL_VERSION_STRING " - the DIL compiler\n"
        "\n"
        "usage: dilc <input.dil> -o <outdir> [--namespace <ns>] [--emit-to <dir>]\n"
        "                                    [--max-layout-passes <n>]\n"
        "                                    [--controls <dir>] [--style <name>]\n"
        "       dilc <input.req> -o <outdir> [--namespace <ns>] [--emit-to <dir>]\n"
        "       dilc <input.dil> -o <outdir> --requests <api.req>...\n"
        "       dilc --dump-req <input.req>\n"
        "       dilc <input.qry> -o <outdir> [--namespace <ns>] [--emit-to <dir>]\n"
        "                                    [--with <other.qry>]... [--sqlite <engine>]\n"
        "       dilc --dump-qry <input.qry> [--with <other.qry>]...\n"
        "       dilc <input.dil> -o <outdir> --queries <app.qry>...\n"
        "       dilc --registry <out.cpp> <input.dil>... [--namespace <ns>]\n"
        "       dilc --extract-strings <out.pot> <input.dil>...\n"
        "       dilc --compile-catalog <lang.po> -o <outdir> [--emit-to <dir>] [--use-fuzzy]\n"
        "       dilc --compile-icons <manifest> -o <outdir> [--emit-to <dir>]\n"
        "\n"
        "  -o <dir>                 where the generated .h/.cpp go (created if missing)\n"
        "  --namespace <ns>         C++ namespace for the generated classes (default: ui\n"
        "                           for a .dil, req for a .req)\n"
        "  --dump-req               instead of code, print a .req's blocks as they stand\n"
        "                           once `use` has been resolved -- what dilc compiles,\n"
        "                           and what the device's descriptors will say\n"
        "  --dump-qry               the same for a .qry: every block with `use` applied, and\n"
        "                           the SQL of each combination its holes can write\n"
        "  --with <file.qry>        another .qry of this app: its Databases are visible to\n"
        "                           this one, and its ids and enums must not collide\n"
        "  --sqlite <engine>        the SQLite a .qry is checked against and written for:\n"
        "                           bundled (default; the amalgamation an app links) or\n"
        "                           android (3.22.0, Android 9's, for an app built\n"
        "                           SQLITE system)\n"
        "  --requests <file.req>    the requests this .dil's `Request` elements name;\n"
        "                           repeatable, checked where they are written\n"
        "  --request-namespace <ns> the namespace those .req files were compiled into\n"
        "                           (req by default), for the classes the screen calls\n"
        "  --queries <file.qry>     the queries this .dil's `Query` elements name;\n"
        "                           repeatable, checked where they are written\n"
        "  --query-namespace <ns>   the namespace those .qry files were compiled into\n"
        "                           (qry by default)\n"
        "  --routes <file.nav>      the routes this .dil may call and its Navigator serves\n"
                "  --nav-notes              with --routes: print what serves each route (the page\n"
        "                           that holds it, created on demand, a popup)\n"
        "  --links <a,b>            for a .nav: the app's link prefixes (dil_app LINKS),\n"
        "                           what Nav.open() strips and <route>Url() builds\n"
        "  --dump-secrets           print auth values in the generated .http and curl\n"
        "                           files rather than <redacted>\n"
        "  --emit-to <dir>          also write a readable copy here, for inspecting codegen\n"
        "  --hlsl-fxc <fxc.exe>     a Windows build: translate each ShaderEffect's GLSL to\n"
        "                           HLSL, compile it with fxc, and carry the bytecode\n"
        "  --hlsl-dump <dir>        write each ShaderEffect's complete HLSL to <dir>/hlsl<N>.hlsl\n"
        "  --spirv <dir>            check each ShaderEffect's GLSL and write it as SPIR-V to\n"
        "                           <dir>/shader<N>.spv (Vulkan; Linux builds)\n"
        "  --spirv-embed            a Linux build: carry each ShaderEffect's SPIR-V in the\n"
        "                           generated code, registered under its GLSL (the Vulkan backend)\n"
        "  --spirv-builtins <out.h> write DIL's built-in shaders as SPIR-V word arrays\n"
        "                           into a header, and exit\n"
        "  --msl <dir>              check each ShaderEffect's GLSL and write it as Metal\n"
        "                           Shading Language to <dir>/shader<N>.metal (macOS builds)\n"
        "  --msl-embed              a macOS build: carry each ShaderEffect's MSL in the\n"
        "                           generated code, registered under its GLSL (the Metal backend)\n"
        "  --msl-builtins <out.h>   write DIL's built-in shaders as MSL source strings into a\n"
        "                           header, and exit\n"
        "  --regex                  the app is built with REGEX: RegExp() may take a\n"
        "                           pattern made while running\n"
        "  --max-layout-passes <n>  most layout passes a chain of bindings may need\n"
        "                           before it is an error (default: 3)\n"
        "  --controls <dir>         where the controls DIL ships with live (default: the\n"
        "                           dil/controls this dilc was built from)\n"
        "  --module <name>          an opt-in set of elements the app asked for: also\n"
        "                           search <controls>/<name>/ (audio: dil_app's AUDIO)\n"
        "  --argb-colors            colour strings with alpha are #aarrggbb and #argb\n"
        "                           in this app's own files (the controls stay CSS)\n"
        "  --em-font-sizes          a font size is the em rather than the line height;\n"
        "                           the styles' own type sizes are kept as they look\n"
        "  --accessibility          keep Accessible.* (dil_app ACCESSIBILITY); without it\n"
        "                           every Accessible.* is left out, the app's with a warning\n"
        "  --no-tips                none of the app's files writes ToolTip.* (dil_app read\n"
        "                           them): the windows' shared ToolTip is left out\n"
        "  --bake-images            every PNG and JPEG a .dil names by a literal source is\n"
        "                           decoded now and carried as pixels, whatever its size and\n"
        "                           whatever `decode:` says: for a target that draws them from\n"
        "                           where the program holds them and has no decoder (an\n"
        "                           embedded app's BAKE_IMAGES)\n"
        "  --image-formats <list>   webp,avif,heic: the picture formats beyond PNG, JPEG and\n"
        "                           GIF the app asked for (dil_app IMAGE_WEBP / _AVIF / _HEIC);\n"
        "                           a packed asset in another one is an error\n"
        "  --no-app-font            this file's text never follows font::set_app_font()\n"
        "                           (a control's never does; this is for other UI that is\n"
        "                           not the app's, like the preview's own panel)\n"
        "  --style <name>           which style's controls to use: material (the default),\n"
        "                           simple, material2 (Material 2), materialp\n"
        "                           (Material, pill buttons and indigo/pink) or\n"
        "                           fluent (Windows 11's look), cupertino (iOS's),\n"
        "                           materialyou (Material 3 Expressive, dynamic colour)\n"
        "                           or neu (neumorphic: soft surfaces lit by one lamp);\n"
        "                           <controls>/<style> is searched before\n"
        "                           <controls>/common\n"
        "  --registry <out.cpp>     instead of code, write a table of every component\n"
        "                           in the input files, for creating them by name\n"
        "  --dyn-primitives <out.cpp>  write the runtime primitives a data-built tree\n"
        "                           may name and their property setters\n"
        "  --schema <out.json>      write the JSON Schema of data layouts: the\n"
        "                           primitives, and each --dyn component\n"
        "  --dyn <Name>             a component a data-built tree may name: its own\n"
        "                           .dil.cpp registers it with dil::dyn (repeatable)\n"
        "  --extract-strings <out.pot>  instead of code, write a gettext template of\n"
        "                           every dTr()/dTranslate() with a literal source\n"
        "                           text found in the input files\n"
        "  --compile-catalog        the one input is a translated .po; writes\n"
        "                           <outdir>/<lang>.catalog.cpp, which registers\n"
        "                           itself with dil::i18n at static-init time;\n"
        "                           `#, fuzzy` entries are left out, as msgfmt does\n"
        "  --use-fuzzy              with --compile-catalog: keep the fuzzy entries too\n"
        "  --compile-icons          the one input lists SVGs, \"name<TAB>file\" a line;\n"
        "                           writes <outdir>/dil_icons.cpp, which registers them\n"
        "                           by name with the vector icon painter\n"
        "  --debug-lines            a debug build's code: a #line on every DIL\n"
        "                           statement, binding and native block, naming the .dil by\n"
        "                           its absolute path, and <stem>.dil.dilmap beside the code\n"
        "  --check                  analyse the .dil, .req or .qry and report what dilc would\n"
        "                           refuse, without writing anything (no -o needed); what an\n"
        "                           editor's language server runs\n"
        "  --overlay <file> <text>  read <file> as the contents of <text> (an editor's unsaved\n"
        "                           buffer); repeatable\n"
        "  --lint                   the linter's rules after the checks (.dillint beside the file\n"
        "                           says which); alone it checks and lints and writes nothing,\n"
        "                           with -o it lints what it compiles (dil_app LINT)\n"
        "  --format [--write|-i|--check] [--path <file>|--kind <ext>] [file...]\n"
        "                           re-indent .dil/.req/.qry/.nav by bracket depth (stdin to\n"
        "                           stdout with no file); strings, comments and native blocks\n"
        "                           untouched; --check wins over --write: report, exit 1, write\n"
        "                           nothing. Standard input is .dil unless --path names the file\n"
        "                           it stands for (its kind and its .dilformat) or --kind gives\n"
        "                           the extension (req, qry, nav)\n"
        "  --check-app [--all] [--controls <dir>] [--style <name>] <file|dir>...\n"
        "                           --check with the options the app's CMakeLists.txt gives;\n"
        "                           --all: every .dil, .req and .qry the app lists\n"
        "  --lsp                    speak the Language Server Protocol on stdin/stdout:\n"
        "                           diagnostics, completion, hover, go to definition, symbols\n"
        "                           (see zed/ for the Zed integration)\n"
        "  --version                print the DIL version and exit\n";
    return help ? 0 : 2;
}

// A command line dilc refuses, once it has said why: where the options are,
// in a line. The whole page after the one line that mattered -- 140 of them --
// took it off the screen (dilc review 2027-01-01).
int refused()
{
    std::cerr << "dilc: see dilc --help for the options\n";
    return 2;
}

// --check: analyse, report, and stop before anything is written.
bool g_check_only = false;
// --lint: the linter's rules after the checks (dil_lint.cpp). Alone it only
// checks and lints; with -o it lints what it compiles, as dil_app(... LINT) asks.
bool g_lint = false;

// --debug-lines: #line on DIL's own code, and the .dilmap.
bool g_debug_lines = false;

// --nav-notes (or DILC_NAV_NOTES=1): one line per route of each --routes
// table saying what serves it. Quiet otherwise: printed on every compile, it
// was noise in every build log (dilc review 2026-10-19).
bool g_nav_notes = false;

// The name a #line gives a source: as written, or absolute under
// --debug-lines, so a debugger finds the file from any build directory.
std::string line_name(const std::string& input)
{
    if (!g_debug_lines)
        return fs::path(input).generic_string();
    std::error_code ec;
    const fs::path abs = fs::absolute(fs::path(input), ec);
    return (ec ? fs::path(input) : abs.lexically_normal()).generic_string();
}

using dilc::ld::overlays;
using dilc::ld::overlay_key;
using dilc::ld::read_file;
using dilc::ld::write_if_changed;
using dilc::ld::g_controls;
using dilc::ld::g_style;
using dilc::ld::g_no_app_font;
using dilc::ld::g_argb_colors;
using dilc::ld::g_em_font_sizes;
using dilc::ld::g_accessibility;

// `--dyn <Name>`: components a data-built tree may name.
static std::vector<std::string> g_dyn_components;
using dilc::ld::g_loaded_files;
using dilc::ld::find_control;
using dilc::ld::control_names;
using dilc::ld::control_file;
using dilc::ld::under_controls;
using dilc::ld::load_file;


// The manifest the build reads: "<path in the app>\t<file on this machine>".
std::string asset_list(const dilc::File& file)
{
    std::string out;
    for (const dilc::ImageAsset& a : file.images)
    {
        out += a.path;
        out += '\t';
        out += a.file;
        out += '\n';
    }
    return out;
}

// Why the binary grew: for each picture, its size, what its pixels would weigh
// against what the file weighs, and which of the two went in. `decode:` on the
// Image overrides the choice.
void report_images(const std::string& input, const dilc::File& file)
{
    for (const dilc::ImageAsset& a : file.images)
        std::cout << input << ": " << a.path << "  " << a.width << "x" << a.height
                  << "  pixels " << a.pixels << " / file " << a.encoded << " -> "
                  << (a.embedded_rgba ? "pixels embedded\n"
                                      : "file embedded, decoded when first measured\n");
}

void report_warnings(const dilc::Diags& d)
{
    for (const dilc::Diag& it : d.warnings())
        std::cerr << d.file() << ":" << it.loc.line << ":" << it.loc.col
                  << ": warning: " << it.msg << "\n";
}

//-----------------------------------------------------------------------------
// .req -- the requests an app declares
//-----------------------------------------------------------------------------

int report(const dilc::Diags& d);

// The structs a result asks dilc to write go in a namespace named after the
// file, so two .req files may both declare a Person. Sema is told it too: a
// block may not take that name (dilc review 2026-10-19 RN-2).
std::string req_file_ns(const std::string& input)
{
    std::string file_ns;
    for (char c : fs::path(input).stem().string())
        file_ns += (isalnum((unsigned char)c) || c == '_') ? c : '_';
    if (file_ns.empty() || isdigit((unsigned char)file_ns[0]))
        file_ns.insert(file_ns.begin(), '_');
    return file_ns;
}

// The whole of the second front end from here: lex (the same lexer a .dil
// goes through), parse, resolve, emit. No imports and no controls -- a .req
// names nothing outside itself except the C++ its `native { }` includes.
int compile_req(const std::string& input, const std::string& outdir, const std::string& emit_to,
                const std::string& ns, bool dump, bool secrets)
{
    std::string src;
    if (!read_file(input, src))
    {
        std::cerr << "dilc: cannot read " << input << "\n";
        return 1;
    }

    dilc::Diags diags(input);

    const std::vector<dilc::Token> toks = dilc::lex(src, diags);
    dilc::ReqFile                  file = dilc::req_parse(toks, diags);

    const std::string stem    = fs::path(input).stem().string();
    const std::string file_ns = req_file_ns(input);

    dilc::ReqSemaOptions sopt;
    sopt.dir     = fs::path(input).parent_path().generic_string();
    sopt.file_ns = file_ns;

    if (!dilc::req_analyze(file, diags, sopt))
        return report(diags);
    report_warnings(diags);

    if (file.blocks.empty())
    {
        std::cerr << input << ": error: no request declared\n";
        return 1;
    }

    if (g_check_only)
        return 0;

    if (dump)
    {
        std::cout << dilc::req_dump(file);
        return 0;
    }

    dilc::ReqEmitOptions opt;
    opt.ns          = ns;
    opt.file_ns     = file_ns;
    opt.header_name = stem + ".req.h";
    opt.source_name = line_name(input);
    opt.cpp_name    = (fs::path(outdir) / (stem + ".req.cpp")).generic_string();

    const dilc::ReqOutput out = dilc::req_emit(file, opt);

    const fs::path hdr = fs::path(outdir) / (stem + ".req.h");
    const fs::path cpp = fs::path(outdir) / (stem + ".req.cpp");

    if (!write_if_changed(hdr, out.header) || !write_if_changed(cpp, out.source))
        return 1;

    if (!emit_to.empty())
    {
        write_if_changed(fs::path(emit_to) / (stem + ".req.h"),   out.header);
        write_if_changed(fs::path(emit_to) / (stem + ".req.cpp"), out.source);
    }

    // ...and the same requests as something a person can run by hand. Written
    // beside the code, compiled into nothing, and with credentials redacted
    // unless --dump-secrets said otherwise.
    dilc::ReqHttpOptions hopt;
    hopt.source_name = opt.source_name;
    hopt.secrets     = secrets;

    const dilc::ReqHttpOutput runnable = dilc::req_emit_http(file, hopt);
    write_if_changed(fs::path(outdir) / (stem + ".req.http"), runnable.http);
    write_if_changed(fs::path(outdir) / (stem + ".req.curl.sh"), runnable.curl);
    if (!emit_to.empty())
    {
        write_if_changed(fs::path(emit_to) / (stem + ".req.http"), runnable.http);
        write_if_changed(fs::path(emit_to) / (stem + ".req.curl.sh"), runnable.curl);
    }
    return 0;
}

//-----------------------------------------------------------------------------
// .qry -- the queries an app runs
//-----------------------------------------------------------------------------

// The whole of the third front end from here: lex (the same lexer, with
// strings allowed to run over lines: SQL is written that way), parse, resolve,
// check against the schema in dilc's own SQLite, emit. `with` are the app's other
// .qry files, parsed for the Databases and ids they declare.
int compile_qry(const std::string& input, const std::string& outdir, const std::string& emit_to,
                const std::string& ns, bool dump, const std::vector<std::string>& with)
{
    std::string src;
    if (!read_file(input, src))
    {
        std::cerr << "dilc: cannot read " << input << "\n";
        return 1;
    }

    dilc::Diags diags(input);

    const std::vector<dilc::Token> toks = dilc::lex(src, diags, /*multiline_strings*/ true);
    dilc::QryFile                  file = dilc::qry_parse(toks, diags);
    if (diags.failed())
        return report(diags);

    dilc::QrySemaOptions sopt;
    sopt.file = fs::path(input).generic_string();
    sopt.dir  = fs::path(input).parent_path().generic_string();

    std::error_code ec;
    const fs::path  self = fs::weakly_canonical(fs::path(input), ec);
    std::set<fs::path> seen_with;
    for (const std::string& w : with)
    {
        // The app's list names every .qry, this one among them.
        const fs::path other = fs::weakly_canonical(fs::path(w), ec);
        if (!ec && other == self)
            continue;
        // ...and one given twice is one file: its Databases were counted
        // twice (dilc review 2026-10-19 T-16).
        if (!ec && !seen_with.insert(other).second)
            continue;

        std::string text;
        if (!read_file(w, text))
        {
            std::cerr << "dilc: cannot read " << w << "\n";
            return 1;
        }
        dilc::Diags                    wd(w);
        const std::vector<dilc::Token> wt = dilc::lex(text, wd, true);
        std::shared_ptr<dilc::QryFile> wf(new dilc::QryFile(dilc::qry_parse(wt, wd)));
        if (wd.failed())
            return report(wd);
        sopt.context.push_back(wf);
        sopt.context_names.push_back(fs::path(w).generic_string());
        sopt.context_dirs.push_back(fs::path(w).parent_path().generic_string());
    }

    if (!dilc::qry_analyze(file, diags, sopt))
        return report(diags);
    if (!dilc::qry_check(file, diags, sopt))
        return report(diags);
    report_warnings(diags);

    if (file.queries.empty() && file.databases.empty() && file.enums.empty())
    {
        std::cerr << input << ": error: nothing declared\n";
        return 1;
    }

    if (g_check_only)
        return 0;

    if (dump)
    {
        std::cout << dilc::qry_dump(file);
        return 0;
    }

    const std::string stem = fs::path(input).stem().string();

    dilc::QryEmitOptions opt;
    opt.ns          = ns;
    opt.header_name = stem + ".qry.h";
    opt.source_name = line_name(input);
    opt.cpp_name    = (fs::path(outdir) / (stem + ".qry.cpp")).generic_string();

    const dilc::QryOutput out = dilc::qry_emit(file, opt);

    const fs::path hdr = fs::path(outdir) / (stem + ".qry.h");
    const fs::path cpp = fs::path(outdir) / (stem + ".qry.cpp");
    if (!write_if_changed(hdr, out.header) || !write_if_changed(cpp, out.source))
        return 1;

    if (!emit_to.empty())
    {
        write_if_changed(fs::path(emit_to) / (stem + ".qry.h"),   out.header);
        write_if_changed(fs::path(emit_to) / (stem + ".qry.cpp"), out.source);
    }
    return 0;
}

// Two outputs that only make sense together -- a .dil.h and its .dil.cpp --
// written both or neither: each one that changed is written beside itself
// first, then both are moved into place. A failing second write used to leave
// the header new and the source stale (dilc review 2026-10-19 T-24).
bool write_pair_if_changed(const fs::path& a, const std::string& ta, const fs::path& b, const std::string& tb)
{
    std::vector<std::pair<fs::path, fs::path>> staged;   // (temp, target)
    const auto drop = [&]() {
        std::error_code ec;
        for (const auto& s : staged)
            fs::remove(s.first, ec);
    };
    for (const auto& one : { std::make_pair(&a, &ta), std::make_pair(&b, &tb) })
    {
        const fs::path&    p = *one.first;
        const std::string& t = *one.second;
        std::string        old;
        if (read_file(p, old) && old == t)
            continue;
        std::error_code ec;
        if (fs::is_directory(p, ec))
        {
            std::cerr << "dilc: cannot write " << p.string() << ": it is a directory\n";
            drop();
            return false;
        }
        fs::create_directories(p.parent_path(), ec);
        // The temp name carries the process id: a build may run two dilc
        // processes over one file at once (two targets sharing a .dil), and a
        // shared name made one of them fail "cannot write".
        fs::path tmp = p;
#ifdef _WIN32
        tmp += ".dilc-tmp-" + std::to_string((unsigned long)GetCurrentProcessId());
#else
        tmp += ".dilc-tmp-" + std::to_string((long)getpid());
#endif
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        if (out)
        {
            out << t;
            out.close();
        }
        if (!out || out.fail())
        {
            std::cerr << "dilc: cannot write " << p.string() << "\n";
            fs::remove(tmp, ec);
            drop();
            return false;
        }
        staged.push_back({ tmp, p });
    }
    for (size_t i = 0; i < staged.size(); ++i)
    {
        std::error_code ec;
        // A concurrent dilc writing the same file can hold the target for a
        // moment (Windows refuses the replace then): retry briefly, and take
        // a target that already holds this text as written.
        for (int tries = 0; tries < 40; ++tries)
        {
            fs::rename(staged[i].first, staged[i].second, ec);
            if (!ec)
                break;
            std::this_thread::sleep_for(std::chrono::milliseconds(25));
        }
        if (ec)
        {
            std::string now;
            const std::string& want = staged[i].second == a ? ta : tb;
            if (read_file(staged[i].second, now) && now == want)
            {
                fs::remove(staged[i].first, ec);
                continue;
            }
        }
        if (ec)
        {
            std::cerr << "dilc: cannot write " << staged[i].second.string() << ": " << ec.message() << "\n";
            for (size_t k = i; k < staged.size(); ++k)
                fs::remove(staged[k].first, ec);
            return false;
        }
    }
    return true;
}

// A Component nothing in its file names is never made, so the run that
// compiles the file checks nothing inside it, and a mistake there passed
// without a word (dilc review 2026-10-28). Each is said once as a warning,
// and the file is loaded and checked again with them made as if created
// (g_make_unused_components); that run's errors inside them join `diags`.
// Nothing of the second run is written.
void check_unused_components(const std::string& input, const dilc::File& file, dilc::Diags& diags,
                             const dilc::SemaOptions& sopt)
{
    if (file.unused_components.empty())
        return;
    for (const dilc::UnusedComponent& u : file.unused_components)
        diags.warn(u.begin, "Component '" + u.id + "' is never used: nothing creates it, and no "
                            "delegate, sourceComponent or initialItem names it, so nothing is made of "
                            "it (it is still checked)");

    dilc::g_make_unused_components = true;
    dilc::Diags             again(input);
    dilc::File              copy;
    std::vector<fs::path>   stack;
    std::vector<dilc::Info> infos;
    if (load_file(fs::path(input), copy, again, stack, false))
        dilc::analyze(copy, again, sopt, infos);
    dilc::g_make_unused_components = false;

    const auto before = [](const dilc::Loc& a, const dilc::Loc& b) {
        return a.line < b.line || (a.line == b.line && a.col <= b.col);
    };
    for (const dilc::Diag& d : again.items())
        for (const dilc::UnusedComponent& u : file.unused_components)
            if (d.loc.file == 0 && before(u.begin, d.loc) && before(d.loc, u.end))
            {
                diags.error(d.loc, d.msg);
                break;
            }
}

int report(const dilc::Diags& d)
{
    report_warnings(d);
    for (const dilc::Diag& it : d.items())
    {
        // An error inside an imported component names the file it was written
        // in: the loader stamped that file's tokens, and sema's line and
        // column already count in it (dilc review pass 2, 2026-10-18).
        const char* file = dilc::loc_file_name(it.loc.file);
        std::cerr << (file ? file : d.file()) << ":" << it.loc.line << ":" << it.loc.col
                  << ": error: " << it.msg << "\n";
    }

    const size_t n = d.items().size();
    std::cerr << "dilc: " << n << (n == 1 ? " error\n" : " errors\n");
    return 1;
}

// The registry form. Component names are syntax, so each file is only lexed
// and parsed: checking it is the per-file run's job, and that run fails the
// build on its own.
int write_registry(const std::vector<std::string>& inputs, const std::string& out,
                   const std::string& ns)
{
    std::vector<dilc::RegistryUnit> units;

    for (const std::string& input : inputs)
    {
        std::string src;
        if (!read_file(input, src))
        {
            std::cerr << "dilc: cannot read " << input << "\n";
            return 1;
        }

        dilc::Diags diags(input);

        std::vector<dilc::Token> toks = dilc::lex(src, diags);
        if (diags.failed())
            return report(diags);

        const dilc::File file = dilc::parse(toks, diags, false, dilc::kNestCompiling);
        if (diags.failed())
            return report(diags);

        // A file of globals alone -- a style's theme.dil -- is fine.
        if (file.components.empty() && file.globals.empty() && file.native_elements.empty() &&
            file.native_types.empty())
        {
            std::cerr << input << ": error: no component declared\n";
            return 1;
        }

        dilc::RegistryUnit unit;
        const std::string  stem = fs::path(input).stem().string();
        unit.header = stem + ".dil.h";
        unit.source = fs::path(input).generic_string();

        // The registry includes <stem>.dil.h and calls the stem's globals
        // table: two files of one stem, in different folders, would name the
        // same header and the same function (review 2026-11-08).
        for (const dilc::RegistryUnit& prev : units)
            if (prev.header == unit.header)
            {
                std::cerr << input << ": error: " << prev.source << " has the same name, " << stem
                          << ".dil, and both would generate " << unit.header
                          << "; rename one of them\n";
                return 1;
            }

        // The preview edits globals too, and each file's table is a function
        // named after its stem. Parsing is enough to know whether there is one.
        if (!file.globals.empty())
        {
            unit.globals_fn = dilc::globals_table_name(stem);
        }

        for (const dilc::Component& c : file.components)
        {
            // Two classes of one name in one namespace would not link, and a
            // lookup by name could not tell them apart anyway.
            std::string other;
            for (const dilc::RegistryUnit& prev : units)
                for (const std::string& n : prev.components)
                    if (n == c.name)
                        other = prev.source;
            for (const std::string& n : unit.components)
                if (n == c.name)
                    other = unit.source;

            if (!other.empty())
            {
                std::cerr << input << ":" << c.loc.line << ":" << c.loc.col
                          << ": error: component '" << c.name
                          << "' is also declared in " << other << "\n";
                return 1;
            }

            unit.components.push_back(c.name);
        }

        units.push_back(std::move(unit));
    }

    if (g_check_only)
        return 0;   // --check writes nothing, the registry included (T-23)
    return write_if_changed(out, dilc::emit_registry(units, ns)) ? 0 : 1;
}

//-----------------------------------------------------------------------------
// --extract-strings, a .pot template of every dTr()/dTranslate() call
//-----------------------------------------------------------------------------
//
// Scoped to element property assignments, states, repeated blocks' lists,
// block properties, a component's own property defaults and a global's --
// where translated UI text is written in practice. A call inside
// a handler or a function body is not walked (dilc has no reason to build a
// generic statement walker just for this), and an argument that is not a
// plain string literal is skipped, the same as usual extraction tools: there is no
// source text to put in a catalog for one dilc cannot evaluate at build time.

// --controls, --style and --module name directories: one that is not there
// came out as "unknown name 'Theme'" inside a control, or as nothing at all
// (dilc review 2026-10-19 T-17). False after saying why.
bool controls_ok()
{
    if (g_controls.empty())
        return true;
    std::error_code ec;
    if (!fs::is_directory(fs::path(g_controls), ec))
    {
        std::cerr << "dilc: error: --controls " << g_controls << " is not a directory\n";
        return false;
    }
    if (!fs::is_directory(fs::path(g_controls) / g_style, ec))
    {
        std::string styles;
        for (const auto& de : fs::directory_iterator(fs::path(g_controls), ec))
            if (de.is_directory(ec) && fs::exists(de.path() / "theme.dil", ec) &&
                de.path().filename() != "common")
                styles += (styles.empty() ? "" : ", ") + de.path().filename().string();
        std::cerr << "dilc: error: there is no style '" << g_style << "' in " << g_controls
                  << (styles.empty() ? std::string() : " (it has " + styles + ")") << "\n";
        return false;
    }
    // `dynamic` is a language gate (Host { }, dil_dynamic.cmake), not a folder
    // of controls, so it has no directory to look for; `taskbar` likewise
    // (Dil.taskbarProgress.*, dil_desktop_system.cmake's TASKBAR_PROGRESS).
    for (const std::string& m : dilc::ld::g_modules)
        if (m != "dynamic" && m != "taskbar" && !fs::is_directory(fs::path(g_controls) / m, ec))
            std::cerr << "dilc: warning: --module " << m << ": " << (fs::path(g_controls) / m).string()
                      << " does not exist; it adds nothing\n";
    return true;
}

struct PotEntry
{
    std::string context;    // dTranslate's context, or dTr's disambiguation; "" for neither
    std::string msgid;
    bool        plural = false;
    std::vector<std::string> refs;   // "file:line", one per call site, de-duplicated
};

void note_qstr(const dilc::Expr& e, const std::string& file, std::vector<PotEntry>& out)
{
    if (e.builtin != dilc::Builtin::DTr && e.builtin != dilc::Builtin::DTranslate)
        return;

    const bool   translate  = e.builtin == dilc::Builtin::DTranslate;
    const size_t source_idx = translate ? 1 : 0;
    if (e.a.size() <= source_idx || e.a[source_idx]->kind != dilc::ExprKind::StringLit)
        return;   // not a literal: nothing extractable, exactly like lupdate

    PotEntry ent;
    ent.msgid = e.a[source_idx]->text;
    if (translate)
    {
        if (!e.a.empty() && e.a[0]->kind == dilc::ExprKind::StringLit)
            ent.context = e.a[0]->text;
    }
    else if (e.a.size() > 1 && e.a[1]->kind == dilc::ExprKind::StringLit)
    {
        ent.context = e.a[1]->text;
    }
    ent.plural = ent.msgid.find("%n") != std::string::npos;
    // A string a base component wrote counts its line in the base's file
    // (dilc review 2026-10-19 T-12).
    const char* in = e.loc.file != 0 ? dilc::loc_file_name(e.loc.file) : nullptr;
    ent.refs.push_back((in ? std::string(in) : file) + ":" + std::to_string(e.loc.line));

    for (PotEntry& prior : out)
        if (prior.context == ent.context && prior.msgid == ent.msgid)
        {
            if (std::find(prior.refs.begin(), prior.refs.end(), ent.refs[0]) == prior.refs.end())
                prior.refs.push_back(ent.refs[0]);
            prior.plural = prior.plural || ent.plural;
            return;
        }
    out.push_back(std::move(ent));
}

void walk_expr(const dilc::Expr* e, const std::string& file, std::vector<PotEntry>& out)
{
    if (!e)
        return;
    note_qstr(*e, file, out);
    walk_expr(e->object.get(), file, out);
    for (const dilc::ExprPtr& a : e->a)
        walk_expr(a.get(), file, out);
    for (const dilc::InterpPart& p : e->parts)
        if (p.is_expr)
            walk_expr(p.expr.get(), file, out);
}

// gettext escapes only `"` and `\` (and the usual control characters, which
// DIL's own string literals cannot contain unescaped either, so there is
// nothing further to do here).
std::string pot_escape(const std::string& s)
{
    std::string out;
    out.reserve(s.size());
    for (char c : s)
    {
        if (c == '"' || c == '\\')
            out += '\\';
        if (c == '\n' || c == '\t' || c == '\r')
        {
            out += c == '\n' ? "\\n" : c == '\t' ? "\\t" : "\\r";
            continue;
        }
        out += c;
    }
    return out;
}

// `routes`: the --routes the screens are compiled with, so a screen that calls
// Nav.* or holds a Navigator is checked as it is when built.
int write_pot(const std::vector<std::string>& inputs, const std::string& out_path,
              const dilc::SemaOptions& sopt, const std::vector<std::string>& routes)
{
    std::vector<PotEntry> entries;
    if (!controls_ok())
        return 2;

    // A catalogue holds every string an app could show, Accessible.name's
    // included, whether or not this build asks for accessibility.
    g_accessibility = true;

    for (const std::string& input : inputs)
    {
        dilc::Diags           diags(input);
        dilc::File            file;
        std::vector<fs::path> stack;
        if (!load_file(fs::path(input), file, diags, stack, false))
            return diags.failed() ? report(diags) : 1;
        dilc::NavCatalog cat;
        if (!routes.empty() && !add_routes(routes, file, diags, cat, fs::path(input)))
            return diags.failed() ? report(diags) : 1;

        // As the compile itself is analysed: the controls' names for "did you
        // mean", the app's --argb-colors, and dil_* for DIL's own files.
        dilc::SemaOptions one = sopt;
        one.control_names     = control_names();
        const bool is_control = under_controls(fs::path(input));
        one.argb_colors        = g_argb_colors && !is_control && !g_no_app_font;
        one.dil_names         = is_control || g_no_app_font;

        std::vector<dilc::Info> infos;
        if (!dilc::analyze(file, diags, one, infos))
            return report(diags);

        for (const dilc::Info& info : infos)
        {
            if (!info.comp)
                continue;
            // A component of the app's that this file only reads is its own
            // file's to extract. A shipped control's is not anyone's file, so
            // its words come with the screen that uses it: Dialog's dTr("Cancel"),
            // TimePicker's dTr("AM") land in the app's template, for the app's
            // catalog to translate once (controls review 2026-10-21).
            if (info.comp->imported)
            {
                const char* from = info.comp->loc.file != 0 ? dilc::loc_file_name(info.comp->loc.file) : nullptr;
                if (!from || !under_controls(fs::path(from)))
                    continue;
            }
            for (const dilc::PropDecl& p : info.comp->props)
                walk_expr(p.init.get(), input, entries);
            for (const dilc::Element* e : info.elements)
            {
                for (const dilc::Assignment& a : e->props)
                    walk_expr(a.value.get(), input, entries);
                // A state's text, a repeated block's list, a material's and a
                // block property's values are UI text like any binding (dilc
                // review 2026-10-19 T-9).
                for (const dilc::Assignment& a : e->material)
                    walk_expr(a.value.get(), input, entries);
                for (const dilc::StateDecl& st : e->states)
                    for (const dilc::StateChange& c : st.changes)
                        walk_expr(c.value.get(), input, entries);
                for (const dilc::PropDecl& p : e->block_props)
                    walk_expr(p.init.get(), input, entries);
                walk_expr(e->repeat_model.get(), input, entries);
                // A repeated block is a placeholder the element list may not
                // hold: its list is read through the element it is in.
                for (const dilc::ElementPtr& ch : e->children)
                    if (ch && ch->repeat)
                        walk_expr(ch->repeat_model.get(), input, entries);
            }
        }
        // ...and a global's property defaults, for the globals this file declares.
        for (const dilc::GlobalDecl& g : file.globals)
        {
            if (g.imported)
                continue;
            for (const dilc::PropDecl& p : g.props)
                walk_expr(p.init.get(), input, entries);
        }
    }

    std::ostringstream o;
    o << "# Extracted by dilc --extract-strings. Translate msgstr (and each\n"
         "# msgstr[N] for an entry with msgid_plural) and pass the result to\n"
         "# dilc --compile-catalog.\n"
         "msgid \"\"\n"
         "msgstr \"\"\n"
         "\"MIME-Version: 1.0\\n\"\n"
         "\"Content-Type: text/plain; charset=UTF-8\\n\"\n"
         "\"Content-Transfer-Encoding: 8bit\\n\"\n"
         "\"Plural-Forms: nplurals=2; plural=(n != 1);\\n\"\n\n";

    for (const PotEntry& e : entries)
    {
        for (const std::string& r : e.refs)
            o << "#: " << r << "\n";
        if (!e.context.empty())
            o << "msgctxt \"" << pot_escape(e.context) << "\"\n";
        if (e.plural)
        {
            o << "msgid \"" << pot_escape(e.msgid) << "\"\n"
                 "msgid_plural \"" << pot_escape(e.msgid) << "\"\n"
                 "msgstr[0] \"\"\n"
                 "msgstr[1] \"\"\n\n";
        }
        else
        {
            o << "msgid \"" << pot_escape(e.msgid) << "\"\n"
                 "msgstr \"\"\n\n";
        }
    }

    if (g_check_only)
        return 0;   // --check writes nothing, the .pot included (T-23)
    return write_if_changed(out_path, o.str()) ? 0 : 1;
}

//-----------------------------------------------------------------------------
// --compile-catalog, a translated .po into a dil::i18n::Catalog
//-----------------------------------------------------------------------------

struct PoEntry
{
    std::string              context;
    std::string              msgid;
    std::string              msgid_plural;
    std::vector<std::string> msgstr;
    bool                     fuzzy = false;   // `#, fuzzy`: msgmerge's guess, not a translation
    int                      line  = 0;       // where its msgid is, for a duplicate's message
};

// C's escapes, as gettext writes and reads them: \n \t \r \a \b \f \v \" \\
// \' \?, octal \NNN and hex \xHH (dilc review 2026-10-19 T-13).
std::string po_unescape(const std::string& s)
{
    std::string out;
    out.reserve(s.size());
    const auto hex = [](char c) {
        return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10
             : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
    };
    for (size_t i = 0; i < s.size(); ++i)
    {
        if (s[i] == '\\' && i + 1 < s.size())
        {
            ++i;
            switch (s[i])
            {
            case 'n':  out += '\n'; break;
            case 't':  out += '\t'; break;
            case 'r':  out += '\r'; break;
            case 'a':  out += '\a'; break;
            case 'b':  out += '\b'; break;
            case 'f':  out += '\f'; break;
            case 'v':  out += '\v'; break;
            case '"':  out += '"';  break;
            case '\'': out += '\''; break;
            case '?':  out += '?';  break;
            case '\\': out += '\\'; break;
            case 'x':
            {
                int    v = 0;
                size_t k = i + 1;
                while (k < s.size() && k < i + 3 && hex(s[k]) >= 0)
                    v = v * 16 + hex(s[k++]);
                if (k == i + 1)
                    out += "\\x";   // no digit: kept as written
                else
                    out += (char)v;
                i = k - 1;
                break;
            }
            default:
                if (s[i] >= '0' && s[i] <= '7')
                {
                    int    v = 0;
                    size_t k = i;
                    while (k < s.size() && k < i + 3 && s[k] >= '0' && s[k] <= '7')
                        v = v * 8 + (s[k++] - '0');
                    out += (char)(v & 0xFF);
                    i = k - 1;
                }
                else
                    out += s[i];
                break;
            }
        }
        else
            out += s[i];
    }
    return out;
}

// `rest` starts at the opening quote (whitespace already trimmed off the
// keyword before it); reads one "..." literal, unescaped.
std::string read_po_quoted(const std::string& rest)
{
    const size_t open = rest.find('"');
    if (open == std::string::npos)
        return std::string();
    std::string body;
    for (size_t i = open + 1; i < rest.size() && rest[i] != '"'; ++i)
    {
        if (rest[i] == '\\' && i + 1 < rest.size())
        {
            body += rest[i];
            body += rest[i + 1];
            ++i;
        }
        else
            body += rest[i];
    }
    return po_unescape(body);
}

// Blank-line-separated entries, msgctxt/msgid/msgid_plural/msgstr[N] each
// optionally continued by one or more bare "..." lines right after -- exactly
// what xgettext/msgfmt write and what --extract-strings's own .pot above
// does too, so a file this dilc wrote round-trips.
void parse_po(const std::string& src, std::vector<PoEntry>& out, const std::string& path)
{
    std::istringstream in(src);
    std::string        line;

    PoEntry cur;
    bool    have = false;
    int     active = 0;   // 0 none, 1 msgctxt, 2 msgid, 3 msgid_plural, 4 msgstr[active_idx]
    int     active_idx = 0;
    bool    pending_fuzzy = false;   // a `#, fuzzy` line read before the entry's keywords
    int     lineno = 0;

    auto flush = [&]() {
        if (have)
            out.push_back(cur);
        cur = PoEntry();
        have   = false;
        active = 0;
    };
    // gettext needs no blank line between entries: a msgctxt, a msgid or a
    // comment after a msgstr starts the next one (dilc review 2026-10-19 T-6).
    auto begin_entry = [&]() {
        if (active == 4)
            flush();
        if (pending_fuzzy)
            cur.fuzzy = true;
        pending_fuzzy = false;
    };
    auto starts_with_word = [](const std::string& t, const char* w) {
        const size_t n = strlen(w);
        return t.size() >= n && t.compare(0, n, w) == 0 &&
               (t.size() == n || t[n] == ' ' || t[n] == '\t' || t[n] == '[');
    };

    while (std::getline(in, line))
    {
        ++lineno;
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        const size_t start = line.find_first_not_of(" \t");
        if (start == std::string::npos)
        {
            flush();
            pending_fuzzy = false;
            continue;
        }
        const std::string t = line.substr(start);
        if (t[0] == '#')
        {
            // A comment after a msgstr belongs to the next entry.
            if (active == 4)
                flush();
            // `#, fuzzy, c-format`: the flags of the entry that follows.
            if (t.size() > 1 && t[1] == ',')
            {
                std::string flags = t.substr(2), one;
                for (const char c : flags + ",")
                {
                    if (c == ',' || c == ' ' || c == '\t')
                    {
                        if (one == "fuzzy")
                            pending_fuzzy = true;
                        one.clear();
                    }
                    else
                        one += c;
                }
            }
            continue;   // #~ obsolete, #| previous, #: references, # and #. comments
        }

        if (starts_with_word(t, "msgctxt"))
        {
            begin_entry();
            have = true;
            cur.context = read_po_quoted(t.substr(7));
            active = 1;
        }
        else if (starts_with_word(t, "msgid_plural"))
        {
            have = true;
            cur.msgid_plural = read_po_quoted(t.substr(12));
            active = 3;
        }
        else if (starts_with_word(t, "msgid"))
        {
            if (active != 1)
                begin_entry();   // after a msgctxt it is the same entry
            else if (pending_fuzzy)
            {
                cur.fuzzy     = true;
                pending_fuzzy = false;
            }
            have = true;
            cur.msgid = read_po_quoted(t.substr(5));
            cur.line  = lineno;
            active = 2;
        }
        else if (t.compare(0, 7, "msgstr[") == 0)
        {
            have = true;
            const size_t close = t.find(']');
            const int    idx   = close != std::string::npos ? atoi(t.c_str() + 7) : 0;
            // A plural form's index is 0..5 in every language gettext knows:
            // `msgstr[-1]` wrote before the vector and `msgstr[2000000000]`
            // asked for 64 GB (dilc review 2026-11-01). Such a line is skipped.
            if (close == std::string::npos || idx < 0 || idx > 31)
            {
                std::cerr << path << ":" << lineno << ": warning: '" << t.substr(0, close == std::string::npos ? 8 : close + 1)
                          << "' is not a plural form's msgstr[0..31]; the line is skipped\n";
                active = 0;
                continue;
            }
            if ((int)cur.msgstr.size() <= idx)
                cur.msgstr.resize((size_t)idx + 1);
            cur.msgstr[(size_t)idx] = read_po_quoted(t.substr(close + 1));
            active     = 4;
            active_idx = idx;
        }
        else if (starts_with_word(t, "msgstr"))
        {
            have = true;
            if (cur.msgstr.empty())
                cur.msgstr.push_back(std::string());
            cur.msgstr[0] = read_po_quoted(t.substr(6));
            active     = 4;
            active_idx = 0;
        }
        else if (t[0] == '"')
        {
            const std::string add = read_po_quoted(t);
            switch (active)
            {
            case 1: cur.context += add; break;
            case 2: cur.msgid += add; break;
            case 3: cur.msgid_plural += add; break;
            case 4:
                if ((int)cur.msgstr.size() > active_idx)
                    cur.msgstr[(size_t)active_idx] += add;
                break;
            default: break;
            }
        }
    }
    flush();
}

// The `Plural-Forms: nplurals=N; plural=EXPR;` header, read from the one
// entry with an empty msgid (gettext's convention for a catalog's own
// metadata). The expression is not compiled into the app: dilc evaluates it
// (PluralExpr below) and finds the family it is -- one of dil_i18n.h's
// PluralRule, or one of dil_plural_rules.h's functions, which only then is
// linked. An expression that is none of them is warned about and compiled as
// the nearest common rule (dilc review 2026-10-19 T-7).
struct PluralHeader
{
    bool        found    = false;   // a Plural-Forms line was there
    int         nplurals = 2;       // no header: the common case, guess English-like
    std::string expr;               // as written, `;` and spaces trimmed
};

PluralHeader po_plural_header(const std::vector<PoEntry>& entries)
{
    PluralHeader h;
    for (const PoEntry& e : entries)
        if (e.msgid.empty() && e.context.empty() && !e.msgstr.empty())
        {
            const std::string& s  = e.msgstr[0];
            const size_t       at = s.find("nplurals=");
            if (at == std::string::npos)
                continue;
            h.found    = true;
            h.nplurals = atoi(s.c_str() + at + 9);
            const size_t p = s.find("plural=", at);
            if (p != std::string::npos)
            {
                size_t end = s.find('\n', p);
                if (end == std::string::npos)
                    end = s.size();
                std::string x = s.substr(p + 7, end - p - 7);
                while (!x.empty() && (x.back() == ';' || x.back() == ' ' || x.back() == '\t' || x.back() == '\r'))
                    x.pop_back();
                h.expr = x;
            }
            break;
        }
    return h;
}

// A C expression over n, as Plural-Forms writes it: ?: || && == != < > <= >=
// + - * / % ! unary minus, parentheses, n and decimal numbers.
class PluralExpr
{
public:
    explicit PluralExpr(const std::string& s) : s_(s) {}

    bool parse()
    {
        root_ = ternary();
        skip();
        return ok_ && root_ >= 0 && i_ == s_.size();
    }

    // False when it divides by zero for this n.
    bool eval(long long n, long long& out) const
    {
        bool fine = true;
        out       = run(root_, n, fine);
        return fine;
    }

private:
    struct Node
    {
        char        op = 0;   // 'n', '#' (number), '!', '~' (negate), '?', 'b' (binary, `bin`)
        std::string bin;
        long long v = 0;
        int       a = -1, b = -1, c = -1;
    };

    void skip()
    {
        while (i_ < s_.size() && (s_[i_] == ' ' || s_[i_] == '\t'))
            ++i_;
    }
    bool take(const char* t)
    {
        skip();
        const size_t n = strlen(t);
        if (s_.compare(i_, n, t) != 0)
            return false;
        // `<` must not eat the first half of `<=`; `!` not of `!=`; `=` alone is no operator.
        if (n == 1 && i_ + 1 < s_.size() && s_[i_ + 1] == '=' && (t[0] == '<' || t[0] == '>' || t[0] == '!'))
            return false;
        if (n == 1 && i_ + 1 < s_.size() && ((t[0] == '&' && s_[i_ + 1] == '&') || (t[0] == '|' && s_[i_ + 1] == '|')))
            return false;
        i_ += n;
        return true;
    }
    int add(Node n)
    {
        nodes_.push_back(std::move(n));
        return (int)nodes_.size() - 1;
    }
    int bin(const std::string& op, int a, int b)
    {
        if (a < 0 || b < 0)
        {
            ok_ = false;
            return -1;
        }
        Node n;
        n.op  = 'b';
        n.bin = op;
        n.a   = a;
        n.b   = b;
        return add(n);
    }
    int ternary()
    {
        const int c = lor();
        if (!take("?"))
            return c;
        const int t = ternary();
        if (!take(":"))
        {
            ok_ = false;
            return -1;
        }
        const int f = ternary();
        if (c < 0 || t < 0 || f < 0)
        {
            ok_ = false;
            return -1;
        }
        Node n;
        n.op = '?';
        n.a  = c;
        n.b  = t;
        n.c  = f;
        return add(n);
    }
    int lor()
    {
        int a = land();
        while (take("||"))
            a = bin("||", a, land());
        return a;
    }
    int land()
    {
        int a = eq();
        while (take("&&"))
            a = bin("&&", a, eq());
        return a;
    }
    int eq()
    {
        int a = rel();
        for (;;)
        {
            if (take("=="))
                a = bin("==", a, rel());
            else if (take("!="))
                a = bin("!=", a, rel());
            else
                return a;
        }
    }
    int rel()
    {
        int a = sum();
        for (;;)
        {
            if (take("<="))
                a = bin("<=", a, sum());
            else if (take(">="))
                a = bin(">=", a, sum());
            else if (take("<"))
                a = bin("<", a, sum());
            else if (take(">"))
                a = bin(">", a, sum());
            else
                return a;
        }
    }
    int sum()
    {
        int a = prod();
        for (;;)
        {
            if (take("+"))
                a = bin("+", a, prod());
            else if (take("-"))
                a = bin("-", a, prod());
            else
                return a;
        }
    }
    int prod()
    {
        int a = unary();
        for (;;)
        {
            if (take("*"))
                a = bin("*", a, unary());
            else if (take("/"))
                a = bin("/", a, unary());
            else if (take("%"))
                a = bin("%", a, unary());
            else
                return a;
        }
    }
    int unary()
    {
        if (take("!"))
        {
            Node n;
            n.op = '!';
            n.a  = unary();
            if (n.a < 0)
            {
                ok_ = false;
                return -1;
            }
            return add(n);
        }
        if (take("-"))
        {
            Node n;
            n.op = '~';
            n.a  = unary();
            if (n.a < 0)
            {
                ok_ = false;
                return -1;
            }
            return add(n);
        }
        return primary();
    }
    int primary()
    {
        skip();
        if (++depth_ > 200)
        {
            ok_ = false;
            return -1;
        }
        int r = -1;
        if (take("("))
        {
            r = ternary();
            if (!take(")"))
                ok_ = false;
        }
        else if (i_ < s_.size() && s_[i_] == 'n' &&
                 (i_ + 1 >= s_.size() || !std::isalnum((unsigned char)s_[i_ + 1])))
        {
            ++i_;
            Node n;
            n.op = 'n';
            r    = add(n);
        }
        else if (i_ < s_.size() && std::isdigit((unsigned char)s_[i_]))
        {
            long long v = 0;
            while (i_ < s_.size() && std::isdigit((unsigned char)s_[i_]) && v < 1000000000LL)
                v = v * 10 + (s_[i_++] - '0');
            Node n;
            n.op = '#';
            n.v  = v;
            r    = add(n);
        }
        else
            ok_ = false;
        --depth_;
        return r;
    }

    long long run(int k, long long n, bool& fine) const
    {
        if (k < 0)
        {
            fine = false;
            return 0;
        }
        const Node& x = nodes_[(size_t)k];
        switch (x.op)
        {
        case 'n': return n;
        case '#': return x.v;
        case '!': return !run(x.a, n, fine);
        case '~': return -run(x.a, n, fine);
        case '?': return run(x.a, n, fine) ? run(x.b, n, fine) : run(x.c, n, fine);
        default: break;
        }
        if (x.bin == "&&")
            return run(x.a, n, fine) && run(x.b, n, fine);
        if (x.bin == "||")
            return run(x.a, n, fine) || run(x.b, n, fine);
        const long long a = run(x.a, n, fine), b = run(x.b, n, fine);
        if (x.bin == "==") return a == b;
        if (x.bin == "!=") return a != b;
        if (x.bin == "<")  return a < b;
        if (x.bin == ">")  return a > b;
        if (x.bin == "<=") return a <= b;
        if (x.bin == ">=") return a >= b;
        if (x.bin == "+")  return a + b;
        if (x.bin == "-")  return a - b;
        if (x.bin == "*")  return a * b;
        if ((x.bin == "/" || x.bin == "%") && b == 0)
        {
            fine = false;
            return 0;
        }
        if (x.bin == "/")  return a / b;
        return a % b;
    }

    std::string       s_;
    size_t            i_     = 0;
    bool              ok_    = true;
    int               depth_ = 0;
    int               root_  = -1;
    std::vector<Node> nodes_;
};

// What a catalog's plural rule compiles to: the PluralRule, and for a family
// of dil_plural_rules.h the function plural_fn points at.
struct PluralFamily
{
    const char* label;     // what dilc says it is
    int         nplurals;
    const char* rule;      // dil::i18n::PluralRule::<rule>
    const char* fn;        // dil::i18n::plural::<fn>, or null
    int (*ref)(int);       // the same rule, for matching
};

int pf_none(int) { return 0; }
int pf_one_other(int n) { return n == 1 ? 0 : 1; }
int pf_zero_one_other(int n) { return (n == 0 || n == 1) ? 0 : 1; }
int pf_slavic(int n)
{
    const int m10 = n % 10, m100 = n % 100;
    if (m10 == 1 && m100 != 11)
        return 0;
    if (m10 >= 2 && m10 <= 4 && (m100 < 12 || m100 > 14))
        return 1;
    return 2;
}

const std::vector<PluralFamily>& plural_families()
{
    static const std::vector<PluralFamily> k = {
        { "None", 1, "None", nullptr, pf_none },
        { "OneOther", 2, "OneOther", nullptr, pf_one_other },
        { "ZeroOneOther", 2, "ZeroOneOther", nullptr, pf_zero_one_other },
        { "Icelandic", 2, "Function", "icelandic", dil::i18n::plural::icelandic },
        { "Slavic", 3, "Slavic", nullptr, pf_slavic },
        { "Czech/Slovak", 3, "Function", "czech", dil::i18n::plural::czech },
        { "Polish", 3, "Function", "polish", dil::i18n::plural::polish },
        { "Romanian", 3, "Function", "romanian", dil::i18n::plural::romanian },
        { "Lithuanian", 3, "Function", "lithuanian", dil::i18n::plural::lithuanian },
        { "Latvian", 3, "Function", "latvian", dil::i18n::plural::latvian },
        { "Slovenian", 4, "Function", "slovenian", dil::i18n::plural::slovenian },
        { "Irish", 5, "Function", "irish", dil::i18n::plural::irish },
        { "Arabic", 6, "Function", "arabic", dil::i18n::plural::arabic },
    };
    return k;
}

// The family `h` is, by evaluating its expression for every n up to 2000 and
// a run of large ones and comparing each family's answers. Warns, and gives
// the nearest common rule for its form count, when none matches.
const PluralFamily& plural_family(const PluralHeader& h, const std::string& lang)
{
    const std::vector<PluralFamily>& all = plural_families();
    const auto fallback = [&]() -> const PluralFamily& {
        // The common rule of each count: a wrong form at worst, never a
        // form that does not exist.
        const char* want = h.nplurals <= 1 ? "None" : h.nplurals == 3 ? "Slavic" : "OneOther";
        for (const PluralFamily& f : all)
            if (strcmp(f.label, want) == 0)
                return f;
        return all[1];
    };
    if (!h.found)
        return fallback();   // no Plural-Forms: English-like, as gettext assumes

    std::string why;
    if (h.expr.empty())
        why = "has no plural= expression";
    else
    {
        PluralExpr x(h.expr);
        if (!x.parse())
            why = "is not an expression dilc can read";
        else
        {
            std::vector<long long> got;
            bool                   fine = true;
            const auto             at   = [](int k) { return k <= 2000 ? k : 1000000 + (k - 2001); };
            for (int k = 0; k <= 2200 && fine; ++k)
            {
                long long v = 0;
                fine        = x.eval(at(k), v);
                got.push_back(v);
            }
            if (!fine)
                why = "divides by zero";
            else
            {
                for (const PluralFamily& f : all)
                {
                    bool same = true;
                    for (int k = 0; k <= 2200 && same; ++k)
                        same = got[(size_t)k] == f.ref(at(k));
                    if (!same)
                        continue;
                    if (f.nplurals != h.nplurals)
                    {
                        why = "is the " + std::string(f.label) + " rule, which has " + std::to_string(f.nplurals) +
                              " forms, under nplurals=" + std::to_string(h.nplurals);
                        break;
                    }
                    return f;
                }
                if (why.empty())
                    why = "is not a plural family dilc knows";
            }
        }
    }
    const PluralFamily& fb = fallback();
    std::cerr << "dilc: warning: " << lang << ".po's Plural-Forms (nplurals=" << h.nplurals << "; plural=" << h.expr
              << ") " << why << "; compiling it as the " << fb.label
              << " rule -- some plural strings will pick the wrong form. dilc knows: one form; n != 1; "
                 "n > 1; Icelandic; Russian and the other East/South Slavic; Czech/Slovak; Polish; Romanian; "
                 "Lithuanian; Latvian; Slovenian; Irish; Arabic (dil/runtime/dil_plural_rules.h).\n";
    return fb;
}

// See dil_cxx_literal.h: escaped, and cut into pieces MSVC accepts.
std::string cxx_str(const std::string& s)
{
    return dilc::cxx_string_literal(s);
}

int write_catalog(const std::string& po_path, const std::string& outdir, const std::string& emit_to,
                  bool use_fuzzy)
{
    // A .pot, a .dil or anything else compiled to an empty catalog, exit 0
    // (dilc review 2026-10-19).
    {
        std::string ext = fs::path(po_path).extension().string();
        for (char& c : ext)
            c = (char)std::tolower((unsigned char)c);
        if (ext != ".po")
        {
            std::cerr << "dilc: --compile-catalog takes a translated .po file; " << po_path
                      << (ext == ".pot" ? " is the template -- copy it to <lang>.po and translate it\n"
                                        : " is not one\n");
            return 2;
        }
    }
    std::string src;
    if (!read_file(po_path, src))
    {
        std::cerr << "dilc: cannot read " << po_path << "\n";
        return 1;
    }

    std::vector<PoEntry> raw;
    parse_po(src, raw, po_path);

    const std::string   lang     = fs::path(po_path).stem().string();
    const PluralHeader  ph       = po_plural_header(raw);
    const int           nplurals = ph.nplurals;
    const PluralFamily& family   = plural_family(ph, lang);
    const std::string   rule     = family.rule;

    // msgfmt refuses a (context, msgid) given twice: which one tr() found
    // depended on the binary search (dilc review 2026-10-19 T-13).
    {
        std::map<std::pair<std::string, std::string>, int> seen;
        bool                                               dup = false;
        for (const PoEntry& e : raw)
        {
            if (e.msgid.empty() && e.context.empty())
                continue;
            const auto key = std::make_pair(e.context, e.msgid);
            const auto it  = seen.find(key);
            if (it != seen.end())
            {
                std::cerr << po_path << ":" << e.line << ": error: msgid \"" << e.msgid << "\""
                          << (e.context.empty() ? std::string() : " (msgctxt \"" + e.context + "\")")
                          << " is already translated at line " << it->second << "\n";
                dup = true;
            }
            else
                seen[key] = e.line;
        }
        if (dup)
            return 1;
    }

    struct Entry
    {
        std::string context, msgid, msgstr;
        std::vector<std::string> plural;   // forms 1..nplurals-1
    };
    std::vector<Entry> entries;
    size_t             fuzzy = 0;
    for (const PoEntry& e : raw)
    {
        if (e.msgid.empty() && e.context.empty())
            continue;   // the header
        if (e.msgstr.empty() || e.msgstr[0].empty())
            continue;   // untranslated: tr() already falls back to the source text
        // msgmerge marks the OLD translation fuzzy when the source changed:
        // left out, as msgfmt does, unless --use-fuzzy (msgfmt's -f) asks
        // (dilc review 2026-10-19 T-1).
        if (e.fuzzy && !use_fuzzy)
        {
            ++fuzzy;
            continue;
        }
        Entry out;
        out.context = e.context;
        out.msgid   = e.msgid;
        out.msgstr  = e.msgstr[0];
        for (size_t i = 1; i < e.msgstr.size(); ++i)
            out.plural.push_back(e.msgstr[i]);
        entries.push_back(std::move(out));
    }
    std::sort(entries.begin(), entries.end(), [](const Entry& a, const Entry& b) {
        return a.context != b.context ? a.context < b.context : a.msgid < b.msgid;
    });

    std::ostringstream o;
    o << "// Generated by dilc --compile-catalog from " << po_path << ". Do not edit.\n"
         "#include \"dil/runtime/dil_i18n.h\"\n";
    if (family.fn)
        o << "#include \"dil/runtime/dil_plural_rules.h\"   // " << family.label << "\n";
    o << "\nnamespace {\n\n";

    for (size_t i = 0; i < entries.size(); ++i)
        if (!entries[i].plural.empty())
        {
            o << "const char* const kPlural" << i << "[] = { ";
            for (const std::string& p : entries[i].plural)
                o << cxx_str(p) << ", ";
            o << "};\n";
        }

    o << "\nconst dil::i18n::CatalogEntry kEntries[] = {\n";
    for (size_t i = 0; i < entries.size(); ++i)
    {
        const Entry& e = entries[i];
        o << "    { " << cxx_str(e.context) << ", " << cxx_str(e.msgid) << ", "
          << cxx_str(e.msgstr) << ", "
          << (e.plural.empty() ? "nullptr" : "kPlural" + std::to_string(i)) << ", "
          << e.plural.size() << " },\n";
    }
    o << "};\n\n"
         "const dil::i18n::Catalog kCatalog = {\n"
         "    " << cxx_str(lang) << ", dil::i18n::PluralRule::" << rule << ",\n"
         "    " << (entries.empty() ? "nullptr" : "kEntries") << ", " << entries.size();
    if (family.fn)
        o << ",\n    &dil::i18n::plural::" << family.fn;
    o << "\n"
         "};\n\n"
         "struct Registrar { Registrar() { dil::i18n::register_catalog(&kCatalog); } };\n"
         "Registrar g_registrar;\n\n"
         "} // namespace\n";

    const fs::path cpp = fs::path(outdir) / (lang + ".catalog.cpp");
    if (!write_if_changed(cpp, o.str()))
        return 1;
    if (!emit_to.empty() && !write_if_changed(fs::path(emit_to) / (lang + ".catalog.cpp"), o.str()))
        return 1;

    std::cerr << "dilc: " << lang << ".po -- " << entries.size() << " of " << raw.size()
              << " entries translated, " << nplurals << "-form plurals (" << family.label << ")";
    if (fuzzy)
        std::cerr << "; " << fuzzy << " fuzzy left out (--use-fuzzy keeps them)";
    std::cerr << "\n";
    return 0;
}

//-----------------------------------------------------------------------------
// --compile-icons, the SVGs an app names by string into a dil::VectorIcon table
//-----------------------------------------------------------------------------
//
// A picture whose name is worked out while running -- `Style.icon("add")` is
// "icons/add.svg" -- cannot be found by dilc in the .dil that uses it, so the
// build lists the directories that hold them (ICONS in dil_add_ui) and this
// compiles them all into one generated file. The manifest is the one
// ASSETS uses: "<name the app asks for>\t<file on this machine>" per line.

int write_icons(const std::string& manifest, const std::string& outdir, const std::string& emit_to)
{
    std::string text;
    if (!read_file(manifest, text))
    {
        std::cerr << "dilc: cannot read " << manifest << "\n";
        return 1;
    }

    std::vector<dilc::SvgEntry> icons;
    bool                        ok = true;
    std::map<std::string, std::pair<fs::path, std::string>> icon_files;   // name -> (canonical, as listed)

    size_t at = 0;
    while (at < text.size())
    {
        size_t nl = text.find('\n', at);
        if (nl == std::string::npos)
            nl = text.size();
        std::string line = text.substr(at, nl - at);
        at               = nl + 1;
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        if (line.empty())
            continue;

        const size_t tab = line.find('\t');
        if (tab == std::string::npos)
        {
            std::cerr << manifest << ": error: '" << line << "' is not \"name<TAB>file\"\n";
            ok = false;
            continue;
        }
        dilc::SvgEntry e;
        e.name = line.substr(0, tab);
        // A relative file is the manifest's neighbour, wherever dilc runs: a
        // checked-in manifest then survives the repository moving (one held
        // D:\ paths after it moved to C:, 2026-10-21). Absolute ones -- what
        // the build writes -- are as they were.
        std::string file = line.substr(tab + 1);
        if (!file.empty() && fs::path(file).is_relative())
            file = (fs::path(manifest).parent_path() / fs::path(file)).lexically_normal().string();

        // One name, two pictures: which one showed depended on an unstable
        // sort (dilc review 2026-10-19 T-10). The same file listed twice is
        // one icon.
        {
            std::error_code ec;
            const fs::path  canon = fs::weakly_canonical(fs::path(file), ec);
            const auto      it    = icon_files.find(e.name);
            if (it != icon_files.end())
            {
                if (it->second.first != canon)
                {
                    std::cerr << manifest << ": error: two icons are named '" << e.name << "': "
                              << it->second.second << " and " << file << "\n";
                    ok = false;
                }
                continue;
            }
            icon_files[e.name] = { canon, file };
        }

        std::string svg;
        if (!read_file(file, svg))
        {
            std::cerr << file << ": error: cannot read the icon\n";
            ok = false;
            continue;
        }
        std::string why;
        if (!dilc::compile_svg(svg, e.icon, why))
        {
            std::cerr << file << ": error: " << why << "\n";
            ok = false;
            continue;
        }
        icons.push_back(std::move(e));
    }
    if (!ok)
        return 1;

    // The same order whatever the file system listed first.
    std::sort(icons.begin(), icons.end(),
              [](const dilc::SvgEntry& a, const dilc::SvgEntry& b) { return a.name < b.name; });

    std::ostringstream o;
    o << "// Generated by dilc --compile-icons from " << manifest << ". Do not edit.\n"
         "#include \"dil/runtime/dil_vicon.h\"\n";
    dilc::emit_svg_registry(o, icons);

    if (!write_if_changed(fs::path(outdir) / "dil_icons.cpp", o.str()))
        return 1;
    if (!emit_to.empty() && !write_if_changed(fs::path(emit_to) / "dil_icons.cpp", o.str()))
        return 1;

    size_t shapes = 0;
    for (const dilc::SvgEntry& e : icons)
        shapes += e.icon.paths.size();
    std::cerr << "dilc: " << icons.size() << " icons, " << shapes << " shapes\n";
    return 0;
}

} // namespace

//-----------------------------------------------------------------------------
// .nav -- the routes an app declares
//-----------------------------------------------------------------------------
//
// A .nav is lowered to the text of a global (dil_nav_front.cpp) and that text
// goes through the .dil front end, as if a file beside the .nav had written
// it: <stem>.nav.dil, read from an overlay. Its output is <stem>.nav.h and
// <stem>.nav.cpp, in the UI's namespace.

std::string nav_virtual_path(const dilc::NavFile& f)
{
    return (fs::path(f.source).parent_path() / (f.stem + ".nav.dil")).generic_string();
}

// A diagnostic over the generated overlay points at the route it derives
// from: its line numbers exist nowhere the user can look (dilc review
// 2026-10-18). `map` is nav_global_text's (overlay line, route line) pairs.
//
// A line the map gives route 0 -- the table's own back(), open()'s preamble,
// the replay's -- belongs to no route (dilc review 2026-10-19: "last mark <=
// line" used to pin those on the route before them); it is reported at the
// overlay's own line under `generated`, the overlay as written beside the
// output (compile_nav), so the line exists somewhere the user can look.
dilc::Diags nav_mapped(const dilc::Diags& d, const std::vector<std::pair<int, int>>& map,
                       const std::string& generated)
{
    dilc::Diags out(d.file());
    const auto  mapped = [&](dilc::Loc loc) {
        if (loc.file != 0)
            return loc;   // an imported file's own line: already right
        int  best   = 0;
        bool marked = false;
        for (const auto& m : map)
            if (m.first <= loc.line)
            {
                best   = m.second;
                marked = true;
            }
        if (best > 0)
        {
            loc.line = best;
            loc.col  = 1;
        }
        else if (marked && !generated.empty())
            loc.file = dilc::register_loc_file(generated);
        return loc;
    };
    // Warnings ride the same mapping: a failing compile used to drop them
    // (dilc review pass 2, 2026-10-18).
    for (const dilc::Diag& it : d.warnings())
        out.warn(mapped(it.loc), it.msg);
    for (const dilc::Diag& it : d.items())
        out.error(mapped(it.loc), it.msg);
    return out;
}

int report_nav(const dilc::Diags& d, const std::vector<std::pair<int, int>>& map,
               const std::string& generated = std::string())
{
    return report(nav_mapped(d, map, generated));
}

// The warnings of a .nav that compiled, mapped like its errors: the success
// path printed none (dilc review 2026-10-19 T-21).
void report_nav_warnings(const dilc::Diags& d, const std::vector<std::pair<int, int>>& map,
                         const std::string& generated)
{
    const dilc::Diags out = nav_mapped(d, map, generated);
    for (const dilc::Diag& it : out.warnings())
    {
        const char* file = dilc::loc_file_name(it.loc.file);
        std::cerr << (file ? file : out.file()) << ":" << it.loc.line << ":" << it.loc.col
                  << ": warning: " << it.msg << "\n";
    }
}

int compile_nav(const std::string& input, const std::string& outdir, const std::string& emit_to,
                const std::string& ns, const std::vector<std::string>& links)
{
    std::shared_ptr<dilc::NavFile> nf;
    if (!dilc::nav_load(input, nf))
        return 1;
    const std::string                vpath = nav_virtual_path(*nf);
    std::vector<std::pair<int, int>> nav_map;
    const std::string                text = dilc::nav_global_text(*nf, links, &nav_map);
    overlays()[overlay_key(vpath)]        = text;

    // The lowered global, written beside the output as <stem>.nav.dil: the
    // generated .nav.cpp's #lines and every diagnostic that belongs to no
    // route name it, so their line numbers exist somewhere the user can look
    // (dilc review 2026-10-19 RN-18; they used to name the .nav itself, at
    // lines the .nav does not have).
    const std::string stem      = nf->stem;
    std::string       generated = vpath;
    if (!outdir.empty() && !g_check_only)
    {
        const fs::path gp = fs::path(outdir) / (stem + ".nav.dil");
        // Read back past the overlays: when -o is the .nav's own directory the
        // overlay sits at this very path, and write_if_changed() would find it
        // "unchanged" and write nothing.
        std::string on_disk;
        {
            std::ifstream in(gp, std::ios::binary);
            if (in)
            {
                std::ostringstream ss;
                ss << in.rdbuf();
                on_disk = ss.str();
            }
        }
        bool wrote = on_disk == text;
        if (!wrote)
        {
            std::error_code ec;
            fs::create_directories(gp.parent_path(), ec);
            std::ofstream out(gp, std::ios::binary | std::ios::trunc);
            out << text;
            out.close();
            wrote = !out.fail();
        }
        if (wrote)
            generated = gp.generic_string();
        if (!emit_to.empty())
            write_if_changed(fs::path(emit_to) / (stem + ".nav.dil"), text);
    }

    dilc::Diags           diags(input);
    dilc::File            file;
    std::vector<fs::path> stack;
    if (!load_file(fs::path(vpath), file, diags, stack, false))
        return diags.failed() ? report_nav(diags, nav_map, generated) : 1;
    // Only the table the .nav declares: an imported file's globals got the
    // route-only semantics too (`.push` sugar, no conversions), with baffling
    // errors on plain data globals (dilc review 2026-10-18).
    for (dilc::GlobalDecl& g : file.globals)
        if (g.name == nf->name)
            g.routes = true;

    // The enum and struct parameters, now that their declarations are loaded
    // (RN-3/RN-4): said at the .nav's own lines, so not through the map.
    {
        dilc::Diags td(input);
        if (!dilc::nav_check_types(*nf, file, td))
            return report(td);
    }

    dilc::SemaOptions sopt;
    sopt.control_names = control_names();
    sopt.dil_names     = true;
    std::vector<dilc::Info> infos;
    if (!dilc::analyze(file, diags, sopt, infos))
        return report_nav(diags, nav_map, generated);
    report_nav_warnings(diags, nav_map, generated);
    if (g_check_only)
        return 0;

    dilc::EmitOptions opt;
    opt.ns          = ns;
    opt.header_name = stem + ".nav.h";
    opt.source_name = line_name(generated);
    opt.cpp_name    = line_name((fs::path(outdir) / (stem + ".nav.cpp")).string());
    opt.header_path = line_name((fs::path(outdir) / (stem + ".nav.h")).string());
    opt.app_file    = false;
    const dilc::Output out = dilc::emit(file, infos, opt);

    if (!write_if_changed(fs::path(outdir) / (stem + ".nav.h"), out.header) ||
        !write_if_changed(fs::path(outdir) / (stem + ".nav.cpp"), out.source))
        return 1;
    if (!emit_to.empty())
    {
        write_if_changed(fs::path(emit_to) / (stem + ".nav.h"),   out.header);
        write_if_changed(fs::path(emit_to) / (stem + ".nav.cpp"), out.source);
    }
    return 0;
}

// `--routes app.nav`: each .nav's global joins the .dil being compiled, as an
// import would bring it (<stem>.nav.h included, nothing of it emitted here),
// and every Navigator the file writes is lowered against the tables.
bool add_routes(const std::vector<std::string>& files, dilc::File& file, dilc::Diags& diags,
                dilc::NavCatalog& cat, const fs::path& self)
{
    std::error_code ec;
    const fs::path  me = fs::weakly_canonical(self, ec);
    for (const std::string& input : files)
    {
        std::shared_ptr<dilc::NavFile> nf;
        if (!dilc::nav_load(input, nf))
            return false;
        // The .nav imports this file for its types. A file
        // that calls no route needs no table, and the global would bring it
        // in twice. One that does is a routed screen: the global copies its
        // enums and structs in rather than importing it (a types-only
        // overlay, RN-7), so it gets the table like any other file, and its
        // own declarations of those types become the global's -- declared
        // once, in <stem>.nav.h, which this file's header includes.
        bool imported_by_nav = false, self_routed = false;
        for (size_t i = 0; i < nf->imports.size(); ++i)
            if (fs::weakly_canonical(fs::path(input).parent_path() / nf->imports[i], ec) == me)
            {
                if (i < nf->import_calls.size() && nf->import_calls[i])
                    self_routed = true;
                else
                    imported_by_nav = true;
            }
        if (imported_by_nav)
            continue;
        if (cat.find(nf->name))
        {
            std::cerr << input << ": error: two .nav files declare `routes " << nf->name << "`\n";
            return false;
        }
        cat.files.push_back(nf);
        const std::string vpath = nav_virtual_path(*nf);
        // The links only change what the .nav's own unit says; the global's
        // interface is the same without them.
        overlays()[overlay_key(vpath)] = dilc::nav_global_text(*nf, {});
        std::vector<fs::path> stack;
        const size_t          before   = file.globals.size();
        const size_t          before_e = file.enums.size();
        const size_t          before_s = file.structs.size();
        if (!load_file(fs::path(vpath), file, diags, stack, true))
            return false;
        for (size_t i = before; i < file.globals.size(); ++i)
            if (file.globals[i].name == nf->name)   // not the .nav's imports' globals
                file.globals[i].routes = true;
        // A routed screen's types, copied into the global (RN-7), are here
        // twice now: the file's own declaration (or the import of it that
        // brought it) and the global's copy. One stays; when it is the file's
        // own, the global's header is where its C++ is (it is included).
        const auto dedupe = [&](auto& v, size_t from) {
            for (size_t i = from; i < v.size();)
            {
                size_t had = from;
                for (size_t k = 0; k < from; ++k)
                    if (v[k].name == v[i].name)
                        had = k;
                // The file's own of that name is the same declaration only
                // when the file is the routed screen the .nav imports; any
                // other own one is a genuine clash, left for sema to say.
                if (had == from || (!v[had].imported && !self_routed))
                {
                    ++i;
                    continue;
                }
                v[had].imported = true;
                v.erase(v.begin() + (long)i);
            }
        };
        bool copies = false;
        for (char c : nf->import_calls)
            copies = copies || c;
        if (copies)
        {
            dedupe(file.enums, before_e);
            dedupe(file.structs, before_s);
        }
        const std::string header = nf->stem + ".nav.h";
        if (std::find(file.headers.begin(), file.headers.end(), header) == file.headers.end())
            file.headers.push_back(header);
    }
    std::vector<std::string> notes;
    const bool               ok = dilc::nav_lower(file, cat, diags, &notes);
    const char*              env = nullptr;
#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable : 4996)
#endif
    env = std::getenv("DILC_NAV_NOTES");
#ifdef _MSC_VER
#pragma warning(pop)
#endif
    if (g_nav_notes || (env && *env && *env != '0'))
        for (const std::string& n : notes)
            std::cerr << "dilc: " << n << "\n";
    return ok;
}

//-----------------------------------------------------------------------------
// The requests a .dil is compiled against
//-----------------------------------------------------------------------------
//
// `--requests api.req` puts each .req through the same lex, parse and resolve
// that compiling it does, and keeps the blocks by their id. Nothing is emitted
// from here -- the .req's own dilc run writes its code -- but the .dil front
// end can now say, where it is written, that a `Request` names a request that
// exists and sets fields that request has.

bool load_requests(const std::vector<std::string>& files, const std::string& ns,
                   dilc::ReqCatalog& out)
{
    for (const std::string& input : files)
    {
        std::string src;
        if (!read_file(input, src))
        {
            std::cerr << "dilc: cannot read " << input << "\n";
            return false;
        }

        dilc::Diags diags(input);

        const std::vector<dilc::Token> toks = dilc::lex(src, diags);

        std::shared_ptr<dilc::ReqFile> file(new dilc::ReqFile(dilc::req_parse(toks, diags)));

        dilc::ReqSemaOptions sopt;
        sopt.dir     = fs::path(input).parent_path().generic_string();
        sopt.file_ns = req_file_ns(input);

        if (!dilc::req_analyze(*file, diags, sopt))
        {
            report(diags);
            return false;
        }
        // Not report_warnings(): a .req's warnings belong to the run that
        // compiles it, and printing them again for every .dil compiled against
        // it would say the same thing once per screen.

        const std::string stem = fs::path(input).stem().string();
        for (const dilc::ReqBlock& b : file->blocks)
        {
            dilc::ReqCatalogEntry e;
            e.block  = &b;
            e.header = stem + ".req.h";
            e.ns     = ns;
            e.source = fs::path(input).generic_string();

            if (const dilc::ReqCatalogEntry* seen = out.find(b.id))
            {
                std::cerr << input << ": error: two requests have the id '" << b.id
                          << "'; the other is in " << seen->source << "\n";
                return false;
            }
            out.entries.push_back(e);
        }
        out.files.push_back(file);
    }
    return true;
}

//-----------------------------------------------------------------------------
// The queries a .dil is compiled against
//-----------------------------------------------------------------------------
//
// `--queries app.qry` puts each .qry through the parse, resolve and check that
// compiling it does (each against the others' Databases, as the app's own build
// gives them), and keeps the blocks a `Query` can name by their id. As with
// --requests nothing is emitted from here, and warnings are left to the run that
// compiles the .qry -- they would be said again for every screen.

bool load_queries(const std::vector<std::string>& files, const std::string& ns,
                  dilc::QryCatalog& out)
{
    for (size_t i = 0; i < files.size(); ++i)
    {
        const std::string& input = files[i];
        std::string        src;
        if (!read_file(input, src))
        {
            std::cerr << "dilc: cannot read " << input << "\n";
            return false;
        }

        dilc::Diags                    diags(input);
        const std::vector<dilc::Token> toks = dilc::lex(src, diags, /*multiline_strings*/ true);
        std::shared_ptr<dilc::QryFile> file(new dilc::QryFile(dilc::qry_parse(toks, diags)));
        if (diags.failed())
        {
            report(diags);
            return false;
        }

        dilc::QrySemaOptions sopt;
        sopt.file = fs::path(input).generic_string();
        sopt.dir  = fs::path(input).parent_path().generic_string();
        for (size_t j = 0; j < files.size(); ++j)
        {
            if (j == i)
                continue;
            std::string text;
            if (!read_file(files[j], text))
            {
                std::cerr << "dilc: cannot read " << files[j] << "\n";
                return false;
            }
            dilc::Diags                    wd(files[j]);
            const std::vector<dilc::Token> wt = dilc::lex(text, wd, true);
            std::shared_ptr<dilc::QryFile> wf(new dilc::QryFile(dilc::qry_parse(wt, wd)));
            if (wd.failed())
            {
                report(wd);
                return false;
            }
            sopt.context.push_back(wf);
            sopt.context_names.push_back(fs::path(files[j]).generic_string());
            sopt.context_dirs.push_back(fs::path(files[j]).parent_path().generic_string());
        }

        if (!dilc::qry_analyze(*file, diags, sopt) || !dilc::qry_check(*file, diags, sopt))
        {
            report(diags);
            return false;
        }

        const std::string stem = fs::path(input).stem().string();
        for (const dilc::QryQuery& q : file->queries)
        {
            if (!q.has_query || !q.db)
                continue;
            dilc::QryCatalogEntry e;
            e.q      = &q;
            e.db     = q.db;
            e.header = stem + ".qry.h";
            e.ns     = ns;
            e.source = fs::path(input).generic_string();
            if (const dilc::QryCatalogEntry* seen = out.find(q.final_id))
            {
                std::cerr << input << ": error: two queries have the id '" << q.final_id
                          << "'; the other is in " << seen->source << "\n";
                return false;
            }
            out.entries.push_back(e);
        }
        out.files.push_back(file);
        // A block's Database may be another file's, which this run parsed as
        // context: keep those alive with it.
        for (const auto& c : sopt.context)
            out.files.push_back(c);
    }
    return true;
}

namespace dilc {
int pack_assets_main(const std::string& gen_dir, const std::string& out_path);
int png_to_ico_main(const std::string& png_path, const std::string& ico_path);
int png_to_icons_main(const std::string& png_path, const std::string& out_dir);
int png_to_icns_main(const std::string& png_path, const std::string& icns_path);
}

static int dilc_main(int argc, char** argv);

// Everything dilc does, on a stack with room for it: see dil_stack.h. 256 MB
// of address space, of which only what is used is ever touched.
int main(int argc, char** argv)
{
    int rc = 1;
    dilc::run_with_stack(size_t(256) * 1024 * 1024, [&] {
        // An exception that gets this far -- a path std::filesystem cannot
        // convert, an allocation that cannot be made -- is a bug to report,
        // not an abort with no word (it escaped the thread and terminated the
        // process; dilc review 2026-11-01).
        try
        {
            rc = dilc_main(argc, argv);
        }
        catch (const std::exception& e)
        {
            std::cerr << "dilc: internal error: " << e.what() << "\n";
            rc = 1;
        }
    });
    return rc;
}

static int dilc_main(int argc, char** argv)
{
    std::vector<std::string> inputs;
    std::string              outdir;
    std::string              emit_to;
    std::string              registry;
    std::string              dyn_primitives;
    std::string              dyn_schema;
    std::string              extract_strings;
    bool                     compile_catalog = false;
    bool                     use_fuzzy       = false;   // --use-fuzzy: keep `#, fuzzy` entries
    bool                     sqlite_given    = false;   // --sqlite: only a .qry takes it
    bool                     links_given     = false;   // --links: only a .nav takes it
    bool                     compile_icons   = false;
    bool                     dump_req        = false;
    bool                     dump_secrets    = false;
    bool                     dump_qry        = false;
    std::string              dump_stage;              // with --dump-load: sema up to this pass
    bool                     dump_load       = false;   // rdil's differential tool (dil_dump_load.cpp)
    bool                     dump_sema       = false;   // ...and after it what the checker decided
    std::vector<std::string> with_files;
    std::vector<std::string> request_files;
    std::string              request_ns;
    std::vector<std::string> query_files;
    std::string              query_ns;
    std::vector<std::string> route_files;
    std::vector<std::string> links;
    std::string              ns;              // empty: the input's kind decides

    // Asked on its own, this is all dilc does. A build script uses it to check
    // that the compiler and the runtime in a tree are the same DIL.
    if (argc == 2 && (std::string(argv[1]) == "--version" ||
                      std::string(argv[1]) == "-v"))
    {
        std::cout << "dilc " DIL_VERSION_STRING "\n";
        return 0;
    }

    // Every element kind and the properties it takes, for tools that check
    // other code against DIL.
    if (argc == 2 && std::string(argv[1]) == "--dump-schema")
    {
        dilc::dump_schema(std::cout);
        return 0;
    }

    // DIL's built-in shaders as SPIR-V, for the Vulkan backend.
    if (argc == 3 && std::string(argv[1]) == "--spirv-builtins")
    {
        std::string err;
        if (!dilc::write_builtin_header(argv[2], err))
        {
            std::cerr << "dilc: --spirv-builtins: " << err << "\n";
            return 1;
        }
        return 0;
    }

    // DIL's built-in shaders as MSL, for the Metal backend.
    if (argc == 3 && std::string(argv[1]) == "--msl-builtins")
    {
        std::string err;
        if (!dilc::write_msl_builtin_header(argv[2], err))
        {
            std::cerr << "dilc: --msl-builtins: " << err << "\n";
            return 1;
        }
        return 0;
    }

    // The Windows build's file utilities (dil_pack.cpp).
    if (argc == 4 && std::string(argv[1]) == "--pack-assets")
        return dilc::pack_assets_main(argv[2], argv[3]);
    if (argc == 4 && std::string(argv[1]) == "--png-to-ico")
        return dilc::png_to_ico_main(argv[2], argv[3]);
    if (argc == 4 && std::string(argv[1]) == "--png-to-icons")
        return dilc::png_to_icons_main(argv[2], argv[3]);
    if (argc == 4 && std::string(argv[1]) == "--png-to-icns")
        return dilc::png_to_icns_main(argv[2], argv[3]);

    // A FONTS font marked GLYPHS, cut to the characters the sources write
    // (dil_font_subset.cpp); --ligatures for GLYPHS LIGATURES.
    if ((argc == 5 || (argc == 6 && std::string(argv[5]) == "--ligatures")) &&
        std::string(argv[1]) == "--subset-font")
        return dilc::subset_font_main(argv[2], argv[3], argv[4], argc == 6);

    // The language server for editors: it runs this binary again, with --check,
    // for the diagnostics, and reads and parses the sources itself for the rest.
    if (argc >= 2 && (std::string(argv[1]) == "--format" || std::string(argv[1]) == "--check-app"))
    {
        std::vector<std::string> rest;
        for (int i = 2; i < argc; ++i)
            rest.push_back(argv[i]);
        if (std::string(argv[1]) == "--format")
            return dilc::format_main(rest);
        dilc::LspOptions lo;
        lo.self          = argv[0];
        lo.controls_dir  = g_controls;
        lo.default_style = g_style;
        return dilc::check_app_main(lo, rest);
    }

    // dilc --lint-rules: every rule, its group and what it is by default.
    if (argc == 2 && std::string(argv[1]) == "--lint-rules")
    {
        for (const dilc::LintRule& r : dilc::lint_rules())
            std::printf("%-20s %-12s %-6s %s\n", r.id, r.group,
                        r.level == dilc::LintLevel::Off ? "off" : r.level == dilc::LintLevel::Warn ? "warn" : "error",
                        r.summary);
        return 0;
    }

    if (argc >= 2 && std::string(argv[1]) == "--lsp")
    {
        dilc::LspOptions lo;
        lo.self          = argv[0];
        lo.controls_dir  = g_controls;
        lo.default_style = g_style;
        lo.lint          = true;   // an editor shows the linter's findings as warnings
        for (int i = 2; i < argc; ++i)
            if (std::string(argv[i]) == "--no-lint")
                lo.lint = false;
        for (int i = 2; i + 1 < argc; ++i)
        {
            const std::string a = argv[i];
            if (a == "--controls")
                lo.controls_dir = argv[++i];
            else if (a == "--style")
                lo.default_style = argv[++i];
            // The probes' stand-in for a child that dies without a word: only
            // named on the command line (dilc review 2026-10-21; it was any
            // DILC_LSP_CHILD in the environment).
            else if (a == "--lsp-child")
                lo.child = argv[++i];
        }
        return dilc::lsp_main(lo);
    }

    dilc::SemaOptions sopt;

    std::set<int> input_pos;   // argv indices read as inputs, for the lint re-exec
    for (int i = 1; i < argc; ++i)
    {
        const std::string a = argv[i];
        auto value = [&](const char* what) -> std::string {
            if (i + 1 >= argc)
            {
                std::cerr << "dilc: " << what << " needs an argument\n";
                std::exit(refused());
            }
            return argv[++i];
        };

        if (a == "-o")               outdir   = value("-o");
        else if (a == "--namespace") ns       = value("--namespace");
        else if (a == "--emit-to")   emit_to  = value("--emit-to");
        else if (a == "--controls")  g_controls = value("--controls");
        else if (a == "--style")     g_style    = value("--style");
        else if (a == "--module")    dilc::ld::g_modules.push_back(value("--module"));
        else if (a == "--dyn-primitives") dyn_primitives = value("--dyn-primitives");
        else if (a == "--schema")    dyn_schema = value("--schema");
        else if (a == "--dyn")       g_dyn_components.push_back(value("--dyn"));
        else if (a == "--no-app-font") g_no_app_font = true;
        else if (a == "--argb-colors")  g_argb_colors  = true;
        else if (a == "--em-font-sizes") g_em_font_sizes = true;
        else if (a == "--accessibility") g_accessibility = true;
        else if (a == "--no-tips")       dilc::ld::g_no_tips = true;
        else if (a == "--bake-images")   dilc::ld::g_bake_images = true;
        else if (a == "--image-formats")
        {
            // webp,avif,heic: comma separated, as dil_image_formats.cmake writes it.
            std::string list = value("--image-formats"), one;
            for (size_t k = 0; k <= list.size(); ++k)
            {
                if (k == list.size() || list[k] == ',')
                {
                    // Only the formats there are: `bogus` was accepted (dilc
                    // review 2026-10-19 T-23).
                    if (!one.empty() && one != "webp" && one != "avif" && one != "heic")
                    {
                        std::cerr << "dilc: --image-formats takes webp, avif and heic, not '" << one << "'\n";
                        return refused();
                    }
                    if (!one.empty())
                        dilc::ld::g_image_formats.push_back(one);
                    one.clear();
                }
                else
                {
                    one += list[k];
                }
            }
        }
        else if (a == "--registry")  registry = value("--registry");
        else if (a == "--extract-strings") extract_strings = value("--extract-strings");
        else if (a == "--compile-catalog") compile_catalog = true;
        else if (a == "--use-fuzzy")       use_fuzzy       = true;
        else if (a == "--compile-icons")   compile_icons   = true;
        else if (a == "--dump-req")        dump_req        = true;
        else if (a == "--dump-secrets")    dump_secrets    = true;
        else if (a == "--dump-qry")        dump_qry        = true;
        else if (a == "--dump-load")       { dump_load = true; g_check_only = true; }
        else if (a == "--dump-stage")      { dump_load = true; g_check_only = true; dump_stage = value("--dump-stage"); }
        else if (a == "--dump-sema")       { dump_load = true; dump_sema = true; g_check_only = true; }
        else if (a == "--check")           g_check_only    = true;
        else if (a == "--lint")            g_lint          = true;
        else if (a == "--debug-lines")     g_debug_lines   = true;
        else if (a == "--nav-notes")       g_nav_notes     = true;
        else if (a == "--overlay")
        {
            // The file as the editor holds it, in a copy: read <text> when <file> is asked for.
            const std::string real = value("--overlay");
            const std::string copy = value("--overlay");
            std::ifstream     in(copy, std::ios::binary);
            if (!in)
            {
                // A missing copy silently became an empty file, and the editor
                // showed diagnostics for a blank buffer (dilc review 2026-10-18).
                std::cerr << "dilc: --overlay cannot read " << copy << "\n";
                return 2;
            }
            std::ostringstream ss;
            ss << in.rdbuf();
            std::string text = ss.str();
            if (text.size() >= 3 && (unsigned char)text[0] == 0xEF &&
                (unsigned char)text[1] == 0xBB && (unsigned char)text[2] == 0xBF)
                text.erase(0, 3);   // the BOM is not part of the source, as in read_file()
            overlays()[overlay_key(real)] = std::move(text);
        }
        else if (a == "--with")            with_files.push_back(value("--with"));
        else if (a == "--sqlite")
        {
            sqlite_given = true;
            const std::string engine = value("--sqlite");
            if (!dilc::qry_use_sqlite(engine))
            {
                std::cerr << "dilc: --sqlite is bundled or android, not '" << engine << "'\n";
                return refused();
            }
        }
        else if (a == "--regex")           sopt.regex_runtime = true;
        else if (a == "--hlsl-fxc")
        {
            sopt.hlsl     = true;
            sopt.hlsl_fxc = value("--hlsl-fxc");
        }
        else if (a == "--hlsl-dump")
        {
            sopt.hlsl      = true;
            sopt.hlsl_dump = value("--hlsl-dump");
        }
        else if (a == "--spirv")
        {
            sopt.hlsl      = true;   // the same hook: translate where it is written
            sopt.spirv_dir = value("--spirv");
        }
        else if (a == "--spirv-embed")
        {
            sopt.hlsl         = true;   // the same hook: translate where it is written
            sopt.spirv_embed  = true;
        }
        else if (a == "--msl")
        {
            sopt.hlsl    = true;   // the same hook: translate where it is written
            sopt.msl_dir = value("--msl");
        }
        else if (a == "--msl-embed")
        {
            sopt.hlsl      = true;   // the same hook: translate where it is written
            sopt.msl_embed = true;
        }
        else if (a == "--requests")        request_files.push_back(value("--requests"));
        else if (a == "--request-namespace") request_ns     = value("--request-namespace");
        else if (a == "--queries")         query_files.push_back(value("--queries"));
        else if (a == "--query-namespace") query_ns        = value("--query-namespace");
        else if (a == "--routes")          route_files.push_back(value("--routes"));
        else if (a == "--links")
        {
            // myapp:,https://example.com/app -- comma separated, as dil_inbound.cmake writes it.
            links_given = true;
            std::string list = value("--links"), one;
            for (size_t k = 0; k <= list.size(); ++k)
            {
                if (k == list.size() || list[k] == ',')
                {
                    if (!one.empty())
                        links.push_back(one);
                    one.clear();
                }
                else
                {
                    one += list[k];
                }
            }
        }
        else if (a == "--max-layout-passes")
        {
            const std::string v   = value("--max-layout-passes");
            char*             end = nullptr;
            const long        n   = std::strtol(v.c_str(), &end, 10);
            if (end == v.c_str() || *end != '\0' || n < 1 || n > 64)
            {
                std::cerr << "dilc: --max-layout-passes takes a whole number from 1 to 64\n";
                return refused();
            }
            sopt.max_layout_passes = (int)n;
        }
        else if (a == "-h" || a == "--help") return usage(true);
        else if (a == "--version" || a == "-v")
        {
            // Anywhere on the line, not only alone (T-23).
            std::cout << "dilc " DIL_VERSION_STRING "\n";
            return 0;
        }
        else if (!a.empty() && a[0] == '-')
        {
            std::cerr << "dilc: unknown option " << a << "\n";
            return refused();
        }
        else if (a.empty())
        {
            // "" counted as an input: "only one input file at a time" (T-23).
            std::cerr << "dilc: an empty argument is not a file\n";
            return refused();
        }
        else
        {
            input_pos.insert(i);
            inputs.push_back(a);
        }
    }

    if (g_lint && outdir.empty())
        g_check_only = true;
    if (g_lint && inputs.size() > 1)
    {
        // One file a run, as every other mode: dilc's loaders keep what they
        // read. The same options, each file in turn; the worst exit wins.
        //
        // Only the argv positions read as inputs are dropped -- a flag VALUE
        // that happens to equal an input stays -- and every argument is quoted
        // by the rules of what reads the line back: CommandLineToArgv's on
        // Windows, the POSIX shell's elsewhere (dilc review 2026-10-18).
        auto quote_arg = [](const std::string& s) -> std::string {
#ifdef _WIN32
            // CommandLineToArgv's rules: backslashes before a quote double,
            // and the quote itself is escaped.
            std::string q = "\"";
            size_t      bs = 0;
            for (const char c : s)
            {
                if (c == '\\') { ++bs; continue; }
                if (c == '"')
                {
                    q.append(bs * 2 + 1, '\\');
                    q += '"';
                    bs = 0;
                    continue;
                }
                q.append(bs, '\\');
                bs = 0;
                q += c;
            }
            q.append(bs * 2, '\\');
            q += '"';
            return q;
#else
            std::string q = "'";
            for (const char c : s)
                if (c == '\'')
                    q += "'\\''";
                else
                    q += c;
            q += "'";
            return q;
#endif
        };
        // With -o every run writes <stem>.dil.h/.cpp there: two inputs of one
        // stem would overwrite each other's (dilc review 2026-10-19).
        if (!outdir.empty())
        {
            std::map<std::string, std::string> by_stem;
            for (const std::string& in : inputs)
            {
                const std::string stem = fs::path(in).stem().string();
                const auto        it   = by_stem.find(stem);
                if (it != by_stem.end() && it->second != in)
                {
                    std::cerr << "dilc: " << it->second << " and " << in << " would both be written as "
                              << stem << ".dil.h in " << outdir << "; lint them in separate runs or "
                              << "without -o\n";
                    return 2;
                }
                by_stem[stem] = in;
            }
        }
        int worst = 0;
        for (const std::string& in : inputs)
        {
            std::string cmd = quote_arg(argv[0]);
            for (int k = 1; k < argc; ++k)
            {
                if (input_pos.count(k))
                    continue;
                cmd += " " + quote_arg(argv[k]);
            }
            cmd += " " + quote_arg(in);
            std::cout.flush();
#ifdef _WIN32
            // CreateProcessW, not system(): cmd.exe expands %NAME% even inside
            // quotes, so a file named x%TEMP%y.dil re-ran under another path
            // (dilc review pass 2, 2026-10-18). argv is in the active code
            // page, so that is what the line is widened with; the child gets
            // the standard handles this run was given.
            int          rc = 2;
            std::wstring wcmd;
            if (const int n = MultiByteToWideChar(CP_ACP, 0, cmd.data(), (int)cmd.size(), nullptr, 0))
            {
                wcmd.resize((size_t)n);
                MultiByteToWideChar(CP_ACP, 0, cmd.data(), (int)cmd.size(), &wcmd[0], n);
            }
            STARTUPINFOW si{};
            si.cb         = sizeof(si);
            si.dwFlags    = STARTF_USESTDHANDLES;
            si.hStdInput  = GetStdHandle(STD_INPUT_HANDLE);
            si.hStdOutput = GetStdHandle(STD_OUTPUT_HANDLE);
            si.hStdError  = GetStdHandle(STD_ERROR_HANDLE);
            for (HANDLE h : { si.hStdInput, si.hStdOutput, si.hStdError })
                if (h && h != INVALID_HANDLE_VALUE)
                    SetHandleInformation(h, HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT);
            PROCESS_INFORMATION pi{};
            if (!wcmd.empty() &&
                CreateProcessW(nullptr, &wcmd[0], nullptr, nullptr, TRUE, 0, nullptr, nullptr, &si, &pi))
            {
                WaitForSingleObject(pi.hProcess, INFINITE);
                DWORD ec = 2;
                if (!GetExitCodeProcess(pi.hProcess, &ec))
                    ec = 2;
                CloseHandle(pi.hProcess);
                CloseHandle(pi.hThread);
                rc = (int)ec;
            }
#else
            int rc = std::system(cmd.c_str());
            // system() hands back a wait status, not an exit code: taking it
            // raw made a lint failure exit 0 through the 8-bit truncation, and
            // a spawn failure (-1) look like success.
            if (rc == -1)
                rc = 2;
            else if (WIFEXITED(rc))
                rc = WEXITSTATUS(rc);
            else
                rc = 2;
#endif
            worst = std::max(worst, rc);
        }
        return worst;
    }

    // Which front end this run is, decided by the input's extension alone:
    // .req is the requests an app declares, everything else is .dil. Case
    // does not matter, as the LSP's ext_of() already reads it: FOO.REQ went
    // through the .dil front end (dilc review pass 2, 2026-10-18).
    const auto ext_is = [&](const char* want) {
        if (inputs.size() != 1)
            return false;
        std::string ext = fs::path(inputs[0]).extension().string();
        for (char& c : ext)
            c = (char)std::tolower((unsigned char)c);
        return ext == want;
    };
    const bool is_req = ext_is(".req");

    const bool is_qry = ext_is(".qry");

    const bool is_nav = ext_is(".nav");

    // Options of one front end given to another were accepted silently
    // (dilc review 2026-10-19 T-23).
    if (links_given && !is_nav)
    {
        std::cerr << "dilc: --links is for a .nav (the app's link prefixes)\n";
        return refused();
    }
    if (sqlite_given && !is_qry && query_files.empty())
    {
        std::cerr << "dilc: --sqlite is for a .qry, or a .dil compiled with --queries\n";
        return refused();
    }
    if (use_fuzzy && !compile_catalog)
    {
        std::cerr << "dilc: --use-fuzzy goes with --compile-catalog\n";
        return refused();
    }

    if (is_nav)
    {
        if (!registry.empty() || !extract_strings.empty() || compile_catalog ||
            !request_files.empty() || !query_files.empty() || !route_files.empty())
        {
            std::cerr << "dilc: a .nav is compiled on its own; --registry, --extract-strings, "
                         "--compile-catalog, --requests, --queries and --routes are about .dil\n";
            return refused();
        }
        if (outdir.empty() && !g_check_only)
            return usage();
        return compile_nav(inputs[0], outdir, emit_to, ns.empty() ? "ui" : ns, links);
    }

    if (dump_req && !is_req)
    {
        std::cerr << "dilc: --dump-req takes one .req file\n";
        return refused();
    }
    if ((dump_qry || !with_files.empty()) && !is_qry)
    {
        std::cerr << "dilc: --dump-qry and --with take one .qry file\n";
        return refused();
    }

    if (is_qry)
    {
        if (!registry.empty() || !extract_strings.empty() || compile_catalog ||
            !request_files.empty() || !query_files.empty())
        {
            std::cerr << "dilc: a .qry is compiled on its own; --registry, --extract-strings, "
                         "--compile-catalog, --requests and --queries are about .dil\n";
            return refused();
        }
        if (outdir.empty() && !dump_qry && !g_check_only)
            return usage();
        return compile_qry(inputs[0], outdir, emit_to, ns.empty() ? "qry" : ns, dump_qry,
                           with_files);
    }

    if (is_req)
    {
        if (!registry.empty() || !extract_strings.empty() || compile_catalog ||
            !request_files.empty() || !query_files.empty())
        {
            std::cerr << "dilc: a .req is compiled on its own; --registry, --extract-strings, "
                         "--compile-catalog, --requests and --queries are about .dil\n";
            return refused();
        }
        if (outdir.empty() && !dump_req && !g_check_only)
            return usage();
        return compile_req(inputs[0], outdir, emit_to, ns.empty() ? "req" : ns, dump_req,
                           dump_secrets);
    }

    if (ns.empty())
        ns = "ui";

    // The requests a screen may name, loaded before the mode branches below:
    // --extract-strings runs the same sema over the same .dil, and a Request
    // element is resolved against this.
    dilc::ReqCatalog requests;
    if (!request_files.empty() &&
        !load_requests(request_files, request_ns.empty() ? "req" : request_ns, requests))
        return 1;
    sopt.requests = &requests;

    // ...and the queries a `Query` element may name, the same way.
    dilc::QryCatalog queries;
    if (!query_files.empty() &&
        !load_queries(query_files, query_ns.empty() ? "qry" : query_ns, queries))
        return 1;
    sopt.queries = &queries;

    // The primitives' table needs no input.
    if (!dyn_primitives.empty())
        return write_if_changed(dyn_primitives, dilc::emit_dyn_primitives()) ? 0 : 1;
    if (!dyn_schema.empty())
        return write_if_changed(dyn_schema, dilc::emit_dyn_schema(g_dyn_components)) ? 0 : 1;

    if (!registry.empty())
    {
        if (inputs.empty())
            return usage();
        if (!outdir.empty() || !emit_to.empty())
        {
            std::cerr << "dilc: --registry writes only the table; generate code in a separate run\n";
            return refused();
        }
        return write_registry(inputs, registry, ns);
    }

    if (!extract_strings.empty())
    {
        if (inputs.empty())
            return usage();
        if (!outdir.empty() || !emit_to.empty() || !registry.empty())
        {
            std::cerr << "dilc: --extract-strings writes only the .pot; "
                          "generate code in a separate run\n";
            return refused();
        }
        if (!route_files.empty() &&
            std::find(dilc::ld::g_modules.begin(), dilc::ld::g_modules.end(), "nav") == dilc::ld::g_modules.end())
            dilc::ld::g_modules.push_back("nav");
        return write_pot(inputs, extract_strings, sopt, route_files);
    }

    if (compile_icons)
    {
        if (inputs.size() != 1 || outdir.empty())
        {
            std::cerr << "dilc: --compile-icons takes one manifest and -o <dir>\n";
            return refused();
        }
        return write_icons(inputs[0], outdir, emit_to);
    }

    if (compile_catalog)
    {
        if (inputs.size() != 1 || outdir.empty())
        {
            std::cerr << "dilc: --compile-catalog takes one .po file and -o <dir>\n";
            return refused();
        }
        if (!registry.empty() || !extract_strings.empty())
            return refused();
        return write_catalog(inputs[0], outdir, emit_to, use_fuzzy);
    }

    if (inputs.size() > 1)
    {
        std::cerr << "dilc: only one input file at a time\n";
        return refused();
    }
    if (inputs.empty() || (outdir.empty() && !g_check_only))
        return refused();

    const std::string& input = inputs[0];
    if (!controls_ok())
        return 2;
    if (!dump_stage.empty() && !dilc::sema_stage_known(dump_stage))
    {
        std::cerr << "dilc: --dump-stage: no pass is called '" << dump_stage << "'\n";
        return 2;
    }
    sopt.stop_after = dump_stage;

    // An app with routes has the Navigator (controls/nav, opt-in like
    // controls/inbound).
    if (!route_files.empty() &&
        std::find(dilc::ld::g_modules.begin(), dilc::ld::g_modules.end(), "nav") == dilc::ld::g_modules.end())
        dilc::ld::g_modules.push_back("nav");

    dilc::Diags           diags(input);
    dilc::File            file;
    std::vector<fs::path> stack;
    if (!load_file(fs::path(input), file, diags, stack, false))
        return diags.failed() ? report(diags) : 1;

    // What load_file() made and nothing more, for rdil's differential tool.
    if (dump_load && dump_stage.empty() && !dump_sema)
    {
        report_warnings(diags);
        dilc::dump_load(file, std::cout);
        return 0;
    }

    // The routes the app declares, for the app's own files: the controls
    // name none of them.
    dilc::NavCatalog routes;
    if (!route_files.empty() && !under_controls(fs::path(input)) &&
        !add_routes(route_files, file, diags, routes, fs::path(input)))
        return diags.failed() ? report(diags) : 1;

    sopt.control_names = control_names();

    // Whether this is the app's own file, whose plain text follows the app
    // font and whose colours may be written alpha first, or one of the controls
    // DIL ships, which keep the style's face and CSS's colours.
    const bool is_control = under_controls(fs::path(input));
    sopt.argb_colors = g_argb_colors && !is_control && !g_no_app_font;
    // DIL's own files -- a control, the preview's panel -- may say dil_*.
    sopt.dil_names  = is_control || g_no_app_font;

    std::vector<dilc::Info> infos;
    const bool analyzed = dilc::analyze(file, diags, sopt, infos);
    // --dump-stage: the File as sema's passes up to that one left it.
    if (dump_load)
    {
        dilc::dump_load(file, std::cout);
        if (dump_sema)
            dilc::dump_sema(file, infos, std::cout);
        if (!analyzed || diags.failed())
            return report(diags);
        report_warnings(diags);
        return 0;
    }
    check_unused_components(input, file, diags, sopt);
    if (!analyzed || diags.failed())
        return report(diags);
    report_warnings(diags);

    // --lint: the rules, over the file just checked. An error by `.dillint`
    // fails the run before anything is written.
    if (g_lint && !is_control)
    {
        // Through read_file(), not the disk: with --overlay the AST above came
        // from the editor's buffer, and linting the stale on-disk bytes put
        // suppression comments and token counts out of step with it (dilc
        // review 2026-10-18).
        std::string source;
        dilc::ld::read_file(fs::path(input), source);
        const dilc::LintConfig cfg = dilc::lint_config_for(input);
        for (const std::string& p : cfg.problems)
            std::cerr << input << ": warning: .dillint: " << p << "\n";
        bool failed = false;
        for (const dilc::LintFinding& x : dilc::lint_file(file, infos, input, source, cfg))
        {
            const bool err = x.level == dilc::LintLevel::Error;
            failed = failed || err;
            // A finding in an imported file names that file, as an error does.
            const char* where = x.loc.file != 0 ? dilc::loc_file_name(x.loc.file) : nullptr;
            std::cerr << (where ? std::string(where) : input) << ":" << x.loc.line << ":" << x.loc.col << ": "
                      << (err ? "error" : "warning")
                      << ": " << x.message << " [" << x.rule << "]\n";
        }
        if (failed)
            return 1;
    }

    bool any_own = false;
    for (const dilc::Component& c : file.components)
        any_own = any_own || !c.imported;
    for (const dilc::GlobalDecl& g : file.globals)
        any_own = any_own || !g.imported;   // a file of globals alone
    for (const dilc::NativeElementDecl& n : file.native_elements)
        any_own = any_own || !n.imported;   // ...or of native elements alone
    for (const dilc::NativeTypeDecl& n : file.native_types)
        any_own = any_own || !n.imported;   // ...or of native types
    if (!any_own)
    {
        std::cerr << input << ": error: no component declared\n";
        return 1;
    }

    // --check: what dilc would refuse has been said; nothing is written.
    if (g_check_only)
        return 0;

    const std::string stem = fs::path(input).stem().string();

    dilc::EmitOptions opt;
    opt.ns          = ns;
    opt.header_name = stem + ".dil.h";
    opt.source_name = line_name(input);
    opt.cpp_name    = line_name((fs::path(outdir) / (stem + ".dil.cpp")).string());
    opt.debug_lines = g_debug_lines;
    opt.header_path = line_name((fs::path(outdir) / (stem + ".dil.h")).string());
    opt.requests    = &requests;
    opt.queries     = &queries;

    opt.app_file = !g_no_app_font && !is_control;
    opt.em_font_sizes = g_em_font_sizes && opt.app_file;
    opt.dyn_components = g_dyn_components;

    const dilc::Output out = dilc::emit(file, infos, opt);

    const fs::path hdr = fs::path(outdir) / (stem + ".dil.h");
    const fs::path cpp = fs::path(outdir) / (stem + ".dil.cpp");

    if (!write_pair_if_changed(hdr, out.header, cpp, out.source))
        return 1;
    // --debug-lines: the names dilc made up, in DIL's terms (decision 5).
    if (g_debug_lines && !write_if_changed(fs::path(outdir) / (stem + ".dil.dilmap"), out.dilmap))
        return 1;

    if (!emit_to.empty())
    {
        write_if_changed(fs::path(emit_to) / (stem + ".dil.h"),   out.header);
        write_if_changed(fs::path(emit_to) / (stem + ".dil.cpp"), out.source);
    }

    // What the build has to pack beside the code: one line per picture, the
    // path the device asks for and the file it came from. Always written, empty
    // included, so the build never reads a stale list from an earlier run.
    if (!write_if_changed(fs::path(outdir) / (stem + ".dil.assets"), asset_list(file)))
        return 1;

    report_images(input, file);
    return 0;
}
