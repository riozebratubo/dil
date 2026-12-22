// qt2dil - converts a Qt6/CMake/QML app into a DIL project.
//
//   qt2dil <qt-project-dir> <out-dir> [--cpp rewrite|report] [--style <name>]
//          [--report md,json] [--controls <dir>] [--dil-root <dir>] [--no-gate] [--quiet]
//
// Reads the Qt project's sources -- it never builds or runs the app -- and writes a DIL
// project to <out-dir>, plus CONVERSION.md and conversion.json. Every .dil it writes has
// passed dilc's own loader, parser and sema; what could not be converted is a numbered
// `// TODO(qt2dil:NNN)` placeholder, listed in the report.
#include <cstdio>
#include <cstring>
#include <iostream>

#include "dil/dil_version.h"
#include "dil_loader.h"
#include "dil_stack.h"

#include "qt2dil.h"
#include "qt2dil_convert.h"
#include "qt2dil_project.h"
#include "qt2dil_rules.h"

namespace {

int usage()
{
    std::cerr <<
        "qt2dil " DIL_VERSION_STRING " - converts a Qt6/CMake/QML app to DIL\n"
        "\n"
        "usage: qt2dil <qt-project-dir> <out-dir> [options]\n"
        "\n"
        "  --cpp rewrite|report   rewrite C++ bodies (default), or only audit them\n"
        "  --style <name>         DIL style written into the skeleton (default: material2)\n"
        "  --report md,json       which reports to write (default: both)\n"
        "  --controls <dir>       where DIL's controls live (default: the dil/controls this\n"
        "                         qt2dil was built from)\n"
        "  --dil-root <dir>       the dil/ tree the generated CMakeLists.txt includes\n"
        "  --no-gate              skip the must-compile gate (debugging the converter)\n"
        "  --list-rules           print the QML transform catalog (name, tier, what it does)\n"
        "  --dump-surface         print the C++ class surfaces the converter read, and stop\n"
        "  --quiet                print only the summary line\n"
        "  --help                 this text\n"
        "\n"
        "The Qt project is only read. <out-dir> gets CMakeLists.txt, main.cpp, the manifests,\n"
        "ui/*.dil, the converted C++, CONVERSION.md and conversion.json.\n";
    return 2;
}

int qt2dil_main(int argc, char** argv)
{
    qt2dil::Options opt;
    std::vector<std::string> positional;
    for (int i = 1; i < argc; ++i)
    {
        const std::string a = argv[i];
        const auto value = [&](const char* what) -> std::string {
            if (i + 1 >= argc)
            {
                std::cerr << "qt2dil: " << what << " needs an argument\n";
                std::exit(usage());
            }
            return argv[++i];
        };
        if (a == "--help" || a == "-h")
            return usage();
        else if (a == "--cpp")
        {
            const std::string v = value("--cpp");
            if (v == "rewrite")
                opt.cpp_rewrite = true;
            else if (v == "report")
                opt.cpp_rewrite = false;
            else
            {
                std::cerr << "qt2dil: --cpp takes rewrite or report\n";
                return usage();
            }
        }
        else if (a == "--style")
            opt.style = value("--style");
        else if (a == "--report")
        {
            const std::string v = value("--report");
            opt.report_md   = v.find("md") != std::string::npos;
            opt.report_json = v.find("json") != std::string::npos;
        }
        else if (a == "--controls")
            opt.controls = value("--controls");
        else if (a == "--dil-root")
            opt.dil_root = value("--dil-root");
        else if (a == "--no-gate")
            opt.no_gate = true;
        else if (a == "--list-rules")
        {
            for (const qt2dil::Rule& r : qt2dil::rule_catalog())
                std::cout << r.name << "\t" << r.tier << "\t" << r.doc << "\n";
            return 0;
        }
        else if (a == "-v" || a == "--verbose")
            opt.verbose = true;
        else if (a == "--dump-surface")
            opt.dump_surface = true;
        else if (a == "--quiet")
            opt.quiet = true;
        else if (!a.empty() && a[0] == '-')
        {
            std::cerr << "qt2dil: unknown option " << a << "\n";
            return usage();
        }
        else
            positional.push_back(a);
    }
    if (positional.size() != 2)
        return usage();
    opt.in_dir  = positional[0];
    opt.out_dir = positional[1];

    std::error_code ec;
    if (!qt2dil::fs::is_directory(opt.in_dir, ec))
    {
        std::cerr << "qt2dil: " << opt.in_dir.string() << " is not a directory\n";
        return 1;
    }
    {
        // Converting a project into itself, or into a place the Qt project contains, would mix
        // the two: refuse.
        const qt2dil::fs::path in  = qt2dil::fs::weakly_canonical(opt.in_dir, ec);
        const qt2dil::fs::path out = qt2dil::fs::weakly_canonical(opt.out_dir, ec);
        const qt2dil::fs::path rel = out.lexically_relative(in);
        if (out == in || (!rel.empty() && *rel.begin() != ".."))
        {
            std::cerr << "qt2dil: the output directory must not be inside the Qt project\n";
            return 1;
        }
    }

    // The same controls and style dilc would use: the gate runs dilc's loader in this process.
    if (!opt.controls.empty())
        dilc::ld::g_controls = opt.controls.string();
    dilc::ld::g_style      = opt.style;
    dilc::ld::g_argb_colors = true;
    // QtMultimedia's elements (MediaPlayer, SoundEffect) are DIL's opt-in audio
    // ones: known while converting, and asked for in the output's dil_app()
    // (AUDIO) when the project uses the Multimedia module.
    dilc::ld::g_modules = { "audio" };

    qt2dil::Report rep;
    const int rc = qt2dil::run_conversion(opt, rep);
    std::cout << "qt2dil: " << rep.summary() << "\n";
    return rc;
}

} // namespace

// The converter runs on a stack made for dilc's recursion: sema walks deep trees.
int main(int argc, char** argv)
{
    int rc = 1;
    dilc::run_with_stack(size_t(256) * 1024 * 1024, [&] { rc = qt2dil_main(argc, argv); });
    return rc;
}
