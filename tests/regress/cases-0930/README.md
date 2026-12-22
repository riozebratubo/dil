# dilc review, 2026-09-30 — probe cases

This review covers the compiler code added since the 2026-09-25 review
(`../compiler-cases`): the driver, `--pack-assets`/`--png-to-ico`, the GLSL→HLSL
translator, `--lsp`/`--check`/`--format`, `.qry`, maps, keyed reads, TestCase and
native structs. Run the probes with:

    sh tests/regress/cases-0930/run.sh [dilc.exe] [glob]
    python tests/regress/cases-0930/lsp_smoke.py <abs\path\dilc.exe> <file.dil>

The runner writes its output to `build/dil-review-0930`. "C++ error" means dilc
accepted the file and the NDK clang then rejected the C++ that dilc wrote.

| case | what | result |
|---|---|---|
| p01_keyed_delegate | `Synth.paramValue(modelData)` in a Repeater delegate | C++ error: `i_` undeclared (the key is re-emitted at component scope) |
| p02_keyed_local | key is a block binding's `let`, or the parameter of a function a binding calls | C++ error: `l0_k`, `p_k` undeclared |
| p03_map_keys | `map<real,…>`, `map<color,…>`, `map<list<int>,…>` | dilc accepts all three; color and list fail in C++ (no `std::hash`) |
| p04_testcase_helpers | `verify`/`compare` in a helper that returns bool; a rows tag with `\"` and `\\` | C++ error: `return;` in a non-void function. The tag is escaped twice (`"quote \\\" and…"`) |
| p05_shader_hlsl | casts, atan2, mod, a global const, a helper, with a real fxc | OK |
| p06_shader_glfragcolor | `gl_FragColor` (it is in the rename table) | rejected by the `gl_` check first, so the rename never runs |
| p07_rows_untyped | untyped params on a rows test | the error says to write `test_add(int a)`, which does not parse |
| p08_map_inplace | `m[k] = v`, `m.remove(k)` from a function, read by a binding | OK (marks written) |
| p09_global_sibling | `accent.a` and `base * 2` inside a global | OK |
| q01_binds_in_literals | `'%{q}%'` in a .qry | caught (0 marks vs 1 bind) |
| q02_bind_in_comment | `-- {n}` then `{n}` twice | OK: marks are numbered `?N`, so the unused index is harmless |
| lsp_smoke + `lsp/u.dil` | the whole LSP session, ASCII path | diagnostics, fix-clears, shutdown and exit 0 are OK. A negative position gets the error "invalid string position" |
| lsp_smoke + `utf8_açaí/u.dil` | the same file under an accented directory | **no diagnostics at all** |
| lsp_smoke + `utf8_日本/u.dil` | a CJK directory | "dilc: cannot read …/utf8_??/u.dil" |
| `dilc --check utf8_açaí/u.dil` | driver output encoding | the path is printed in CP1252 (0xE7), not UTF-8 |

## After the fixes (same day)

Every row above was fixed and re-run with `build/dilc/bin/dilc.exe`:

- **p01, p02:** clean C++. A key that is not at component scope polls `Synth::dil_key_rev_any_paramValue()`.
- **p03:** each of the three keys is a dilc error ("a map's key is an int, a string or a bool, not a …").
- **p04:** clean C++, and the checks in a value-returning helper stop with `return {};`. The tag reads `quote \" and back\\slash`, a single escape.
- **p06:** a clear error that names `fColor`.
- **p07:** the error now suggests `test_add(a: int)`.
- **LSP:** diagnostics arrive on ASCII, accented and CJK paths, and a negative position gives completion items. dilc carries a UTF-8 `activeCodePage` manifest.

Also fixed and found along the way:

- The LSP and `--check-app` looked only for `dil_android_app(`, but the apps call `dil_app(` now. So no app config was ever found, and `--check-app` refused every app directory. `zed/tools/dil-task.ps1` had the same problem.
- The LSP publishes diagnostics one call at a time, and drops the results of a check whose file was closed or edited while it ran.
- `--check-app` takes `--controls` and `--style`.
- Maps are `std::map`.

Regression cases added to `tests/runtime-platform/cases`: `ok_keyed_read_scopes`, `err_map_key_type` and `ok_testcase_helper_return`. The suite is at 93/93. The helper scripts are `fix_tc_stop.py`, `fix_lsp_dil_app.py` (the edits) and `sweep.sh`.
