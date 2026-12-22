# DIL in Zed

`.\zed\install.ps1 [-Project <dir>] [-Keymap]`, then in Zed: command palette →
`zed: install dev extension` → `zed\extension`. Re-run the script after rebuilding dilc
(`tests\net-req\req-build-dilc.ps1`) and restart the language server.

| What | Where |
|---|---|
| Language server (`dilc --lsp [--no-lint]`): diagnostics from `dilc --check --lint` (unsaved buffers included, options read from the app's `dil_app()`, the linter's findings as warnings), completion, hover, go to definition, outline, workspace symbols, formatting | `dil/compiler/dil_lsp.cpp` |
| Formatter: `dilc --format [--write\|-i\|--check] [--path p] [file...]` — canonical spacing, indentation by blocks, the author's line breaks and column alignment kept, nothing inside a string, comment or `native { }` touched; `.dilformat` sets the indent | `dil/compiler/dil_format.cpp` |
| Linter: `dilc --lint <file...>`, `dilc --lint-rules`; `.dillint` sets each rule off, warn or error; `// dil-lint: disable <rule>` | `dil/compiler/dil_lint.cpp` |
| Whole-app check: `dilc --check-app --all [--lint] <file\|dir>` | `dil/compiler/dil_lsp.cpp` |
| Grammars: `.dil` (`tree-sitter-dil`), `.req`/`.qry` (`tree-sitter-dilblocks`), `.nav` (`tree-sitter-dilnav`: `routes`, `import`, routes with typed parameters and defaults, `path "…{holes}?k={p}"`, `popup [over r]`, `reload`/`keep`); C++ injected in `native {}`, SQL in `.qry` | `zed/tree-sitter-*` |
| Languages: DIL (`.dil`), DIL Requests (`.req`), DIL Queries (`.qry`), DIL Routes (`.nav`), all served by `dilc --lsp` | `zed/extension/languages/*` |
| Extension (languages, queries, LSP launcher) | `zed/extension` |
| Tasks, settings, debug scenarios → `<project>\.zed\` | `zed/project`, written by `install.ps1` |
| Snippets → `%APPDATA%\Zed\snippets`; key bindings `-Keymap` (ctrl-alt-c check, a app, p preview, s shot, b build, i install, l logcat, d debug build) | `zed/snippets`, `zed/keymap.json` |

What the editor's check cannot mirror: the target-dependent shader steps of a build
(`--hlsl-fxc` on Windows, `--spirv-embed` on Linux, `--msl-embed` on macOS/iOS) need the
build's target, which an editor does not know. The GLSL-ES front end every check runs covers
most of what they refuse; fxc's own refusals still show only in a Windows build. A `.nav`
open in Zed (language DIL Routes) gets its own diagnostics (`dilc --check x.nav`, with the
app's `NAMESPACE`/`LINKS`), formatting and an outline of its routes; re-run `install.ps1`
and reinstall the dev extension once to pick the new language up.

Tests: `python zed/tools/lsp-smoke.py` (server), `python zed/tools/format-test.py`
(formatter over every .dil/.req/.qry), `python zed/tools/grammar-errors.py` (grammar over the corpus),
`python zed/tools/nav-grammar-check.py` (tree-sitter-dilnav over every .nav, plus its corpus
tests in `zed/tree-sitter-dilnav/test/corpus`; also `npx tree-sitter test` there),
`tests/tooling-format-lint/` for the formatter's and linter's own cases (`format-cases.py`,
`lint-cases.py`; `cases-test.ps1` runs both), and `tools/dil-tooling/` for the sweeps over the repo
(`format-sweep.py`, `lint-survey.py`).

## Debugging

Zed's debugger runs the **desktop preview** under CodeLLDB: run the task
*DIL: build debug preview* (ctrl-alt-d; builds with `DIL_PREVIEW_DEBUG_INFO`: `/Zi /Od`),
re-run `install.ps1` so `.zed\debug.json` lists it, then start *DIL preview: \<app\>* (F5).
You step through the runtime and the generated C++ (`build\...\gen\*.dil.cpp`; `native {}`
bodies carry `#line` to the `.dil`). There is no debugger for `.dil` statements themselves,
and the phone is not attached (lldb-server on Android is not set up here).
