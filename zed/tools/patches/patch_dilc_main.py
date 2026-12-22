#!/usr/bin/env python3
"""One-off: adds --check, --overlay and --lsp to dil/compiler/dil_main.cpp.

Kept for the record (the file is CRLF; this normalises it to LF to match, then
back). Idempotent: does nothing if --check is already there.
"""
import os

p = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "..", "dil", "compiler", "dil_main.cpp")
s = open(p, encoding="utf8", newline="").read().replace("\r\n", "\n")

if 'a == "--check"' in s:
    print("already patched")
    raise SystemExit(0)


def rep(old, new):
    global s
    assert s.count(old) >= 1, old
    s = s.replace(old, new, 1)


rep("#include <iostream>\n#include <memory>\n", "#include <iostream>\n#include <map>\n#include <memory>\n")
rep('#include "dil_inherit.h"\n', '#include "dil_inherit.h"\n#include "dil_lsp.h"\n')

rep("""    report_warnings(diags);

    if (file.blocks.empty())
    {
        std::cerr << input << ": error: no request declared\\n";
        return 1;
    }
""", """    report_warnings(diags);

    if (file.blocks.empty())
    {
        std::cerr << input << ": error: no request declared\\n";
        return 1;
    }

    if (g_check_only)
        return 0;
""")

rep("""    report_warnings(diags);

    if (file.queries.empty() && file.databases.empty() && file.enums.empty())
    {
        std::cerr << input << ": error: nothing declared\\n";
        return 1;
    }
""", """    report_warnings(diags);

    if (file.queries.empty() && file.databases.empty() && file.enums.empty())
    {
        std::cerr << input << ": error: nothing declared\\n";
        return 1;
    }

    if (g_check_only)
        return 0;
""")

rep("""        else if (a == "--dump-qry")        dump_qry        = true;
""", """        else if (a == "--dump-qry")        dump_qry        = true;
        else if (a == "--check")           g_check_only    = true;
        else if (a == "--overlay")
        {
            // The file as the editor holds it, in a copy: read <text> when <file> is asked for.
            const std::string real = value("--overlay");
            const std::string copy = value("--overlay");
            std::ifstream     in(copy, std::ios::binary);
            std::ostringstream ss;
            ss << in.rdbuf();
            overlays()[overlay_key(real)] = ss.str();
        }
""")

rep("""        if (outdir.empty() && !dump_qry)
            return usage();""", """        if (outdir.empty() && !dump_qry && !g_check_only)
            return usage();""")
rep("""        if (outdir.empty() && !dump_req)
            return usage();""", """        if (outdir.empty() && !dump_req && !g_check_only)
            return usage();""")
rep("""    if (inputs.empty() || outdir.empty())
        return usage();

    const std::string& input = inputs[0];""", """    if (inputs.empty() || (outdir.empty() && !g_check_only))
        return usage();

    const std::string& input = inputs[0];""")

rep("""        std::cerr << input << ": error: no component declared\\n";
        return 1;
    }

    const std::string stem = fs::path(input).stem().string();

    dilc::EmitOptions opt;""", """        std::cerr << input << ": error: no component declared\\n";
        return 1;
    }

    // --check: what dilc would refuse has been said; nothing is written.
    if (g_check_only)
        return 0;

    const std::string stem = fs::path(input).stem().string();

    dilc::EmitOptions opt;""")

rep("""    dilc::SemaOptions sopt;

    for (int i = 1; i < argc; ++i)""", """    // The language server for editors: it runs this binary again, with --check,
    // for the diagnostics, and reads and parses the sources itself for the rest.
    if (argc >= 2 && std::string(argv[1]) == "--lsp")
    {
        dilc::LspOptions lo;
        lo.self          = argv[0];
        lo.controls_dir  = g_controls;
        lo.default_style = g_style;
        for (int i = 2; i + 1 < argc; i += 2)
        {
            const std::string a = argv[i];
            if (a == "--controls")
                lo.controls_dir = argv[i + 1];
            else if (a == "--style")
                lo.default_style = argv[i + 1];
        }
        return dilc::lsp_main(lo);
    }

    dilc::SemaOptions sopt;

    for (int i = 1; i < argc; ++i)""")

open(p, "w", encoding="utf8", newline="").write(s.replace("\n", "\r\n"))
print("patched", p)
