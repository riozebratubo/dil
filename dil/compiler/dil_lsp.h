// dilc --lsp: a Language Server Protocol server for .dil, .req and .qry, so an
// editor (zed/ has the Zed integration) can show what dilc would say while the
// file is still being typed.
//
// Diagnostics are dilc itself: the server runs this same binary again with
// --check (and --overlay, for what the editor has not saved), against the
// options the app's CMakeLists.txt gives dil_android_app(), so what the editor
// underlines is what the build would refuse. Symbols, definitions, hover and
// completion come from dilc's own lexer and parser, read in-process.
#pragma once

#include <string>
#include <vector>

namespace dilc {

struct LspOptions
{
    std::string self;            // this binary, for the --check runs
    std::string controls_dir;    // where dil/controls live
    std::string default_style;   // the style an app that names none gets
    bool        lint = false;    // the --check runs lint too (dil_lint.h)
    std::string child;           // --lsp-child: what runs the checks instead of `self` (probes)
};

// Serves on stdin/stdout until `exit`; the process's exit code.
int lsp_main(const LspOptions& opt);

// dilc --check-app [--all] <file|dir>...: --check with the app's own options.
int check_app_main(const LspOptions& opt, const std::vector<std::string>& args);

} // namespace dilc
