#!/usr/bin/env python3
"""One-off: --format and --check-app dispatch in dil/compiler/dil_main.cpp (CRLF file). Idempotent."""
import os

p = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "..", "dil", "compiler", "dil_main.cpp")
s = open(p, encoding="utf8", newline="").read().replace("\r\n", "\n")
if '"--check-app"' in s:
    print("already patched")
    raise SystemExit(0)


def rep(old, new):
    global s
    assert old in s, old
    s = s.replace(old, new, 1)


rep("""    if (argc >= 2 && std::string(argv[1]) == "--lsp")
    {""", """    if (argc >= 2 && (std::string(argv[1]) == "--format" || std::string(argv[1]) == "--check-app"))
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

    if (argc >= 2 && std::string(argv[1]) == "--lsp")
    {""")
rep("""        "  --lsp                    speak""", """        "  --format [--write|--check] [file...]\\n"
        "                           re-indent .dil/.req/.qry by bracket depth (stdin to stdout\\n"
        "                           with no file); strings, comments and native blocks untouched\\n"
        "  --check-app [--all] <file|dir>...\\n"
        "                           --check with the options the app's CMakeLists.txt gives;\\n"
        "                           --all: every .dil, .req and .qry the app lists\\n"
        "  --lsp                    speak""")
open(p, "w", encoding="utf8", newline="").write(s.replace("\n", "\r\n"))
print("patched")
