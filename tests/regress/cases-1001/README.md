# dilc review, 2026-10-01 — probe cases

A third pass over `dil/compiler` (after `../compiler-cases`, 2026-09-25, and
`../cases-0930`), run against `build/dilc/bin/dilc.exe` as built 2026-09-30
20:34 (newer than every compiler source). Nothing in the compiler was changed:
these are probes, and the table says what each one showed.

    sh tests/regress/cases-1001/run.sh [dilc.exe] [glob]     # dilc, then clang -fsyntax-only
    pwsh tests/regress/cases-1001/stack_depth.ps1            # nesting depth before a stack overflow
    python tests/regress/cases-1001/gen_stress.py            # large generated inputs
    sh tests/regress/cases-1001/sweep_shadow.sh [gen-dir..]  # -Wshadow over the apps' generated code
    sh tests/regress/cases-1001/sweep_warnings.sh [gen-dir..]

Output goes to `build/dil-review-1001`. "C++ error" means dilc accepted the
file and the NDK clang then refused what dilc wrote; "silent" means both
accepted it and the C++ does something other than the .dil says.

## Found

| case | what | result |
|---|---|---|
| c02_repeat_var_names, c03_delegate_members | `xs.includes(i)` / `xs.indexOf(row)` inside a `for` block or a ListView delegate | **silent**: the helper lambda's own counter is `i_`, the copy's index is `i_` too, so it tests `xs[k] == k` (dil_emit.cpp:1560) |
| c01_single_letter_props | a property `s` in an interpolated string, `"n=" + (s.length)`, `xs.join(s)`; a property `i` in `includes(i)` | **silent**: the lambda's `std::string s_` / `i_` hides the property's storage (dil_emit.cpp:668, 1230, 1589, 1560) |
| c04_global_n_implicit_v | a global's bound property named `n`; `implicitWidth: v * 2` | **silent**: `int n_ = ...; if (n_ == n_) return; n_ = n_;` never stores (dil_emit.cpp:3659); `const float v_ = (v_ * 2)` reads itself (10315). A global's `was` is a C++ error |
| c07_numbered_temps | a property `e1` read in a `for i in 0..n` body; `src1` in a `for x in list` body | **silent**: reads the loop's end `e1_` / the loop's copy `src1_` (dil_emit.cpp:2469, 2437) |
| m01_return_infer | `function f(a) { if (a > 0) return 1; return 2.5 }` | **silent**: returns int, 2.5 becomes 2. Order-dependent: real first gives real. README says an int and a real make a real (dil_sema.cpp:21281) |
| m02_int_local_real | `let xs = [1, 2.5, 3.75]` | **silent**: `std::vector<int>{1, 2, 3}` — typed by the first element, the rest coerced (dil_sema.cpp:22476) |
| m02_int_local_real | `var t = 0; for p in prices { t += p }` | by the rules (the local is an int), but no warning: 0.5+0.25+0.75 is 0 |
| e01_inherit_twoway | `Derived : Base { page <=> me.mine }` on the derived root | **silent**: one-way (`page_ = mine_`), nothing writes `mine` back; `inherit()` drops `Assignment::twoway` (dil_inherit.cpp:274) |
| d01_work_ids | `dl = Work.download(...)`, `Work.cancelDownload(dl)`; `Notification.schedule(t, b, atMs)` | **silent**: a DIL real is a float; the id is 2^40 + ms, so it rounds to a multiple of 131072 and cancels nothing; an absolute time is off by up to ~65 s |
| n02_map_literal_key | `counts["apples"]` on a `map<string, int>`, read or written | C++ error: `map_get`/`map_ptr` deduce K from both the map and the literal (dil.h:2812, 2823) |
| n03_literal_strings | `(on ? "a" : "b") == "a"`, `"a" < "b"` | **silent**: both sides are `const char*` in C++, so pointers are compared (clang: -Wstring-compare) |
| stack_depth.ps1 | an expression of ~170 `+` terms; a `?:` chain of 400; elements nested 800 deep | dilc exits 0xC00000FD with no message (1 MB default stack) |
| a01_nul_in_string | `"a\0b"` | **silent**: `s_ = "a\000b"` stops at the NUL |
| a09_name_collisions, c05_member_names, c03 | properties named `taps_`, `fn_go`, `emit_tapped`, `dirty_`, `ctx`, `n_box` (with an id `box`), `rep0`, `changed`, `seen_content`, `layout_dirty`, `dil_held`; a delegate's own `i`, `o` | C++ error (duplicate member); `reserved_reason()` knows only `n<digits>`/`h<digits>` |
| s01_switch_continue | a `case` ending in `continue` | refused as falling through (dil_parser.cpp:2720) |
| s02_inherit_required | a derived component giving a base's `required` property on its root | still "requires 'label' to be set wherever it is used"; a handler error in the base is also printed once per component it was merged into |
| s03_regex_in_hole | `"{/x/.test(s)}"` | a regex first in a hole is not lexed as one (dil_lexer.cpp:116, `!out.empty()`) |
| a11_strings_quotes | `'{ok ? "}" : "{"}'` | the hole ends at the brace inside the nested double-quoted string (dil_parser.cpp:3414) |
| l01/l02_lexer | `let xs: list<int>= [1]`; `id:` twice; `"\uD83D"`; `größe` | `>=` is one token; the second id wins silently; a lone surrogate is written as invalid UTF-8; one error per byte |
| imp_cycle | a.dil imports sub/b.dil imports ../a.dil | not seen as a cycle (paths compared as written): recurses until the path cannot be opened |
| a07_twoway_cycle | `property int a <=> root.b` | "'Item' has no property 'b'" — it has; a declared two-way cannot point at the component's own property |
| a12_incr_newline | `work()` then `++n` on the next line | read as `work()++` |
| a02_int_div_mod_zero | `2147483647 + 1`, `INT_MIN % -1` | not folded (clang -Winteger-overflow); `dil::mod` guards only 0 |

## Checked clean

- Cycles: aliases, structs, components, states' `extends`, globals' bindings, bases.
- Ids inside `if`/`for`/Component read from outside: refused.
- `switch` and three-part `for` lowering (b02), locals/params/loop variables named as members are (a10, b05: all prefixed), signal parameters `c`/`self` (c06).
- Dependencies through functions, locals, loops, branches, lists, structs, maps, aliases, globals, a property function (f01: masks read by hand).
- In-place writes through nested lists, structs and maps (b04), statements on locals (n01, the map key aside).
- Two-way: two elements on one property, int↔real, a global, `persist`, a struct field, a row (k01).
- WebSocket in a repeated block, bound, aliased, linked (h01). Three blocks deep with Timer, Loader, `if`, block properties (q01).
- Regex: classes with `/`, division beside a regex, counted repeats (guarded when they multiply: r02).
- BOM, CRLF, empty file, 300 chained properties, 3200 statements.
- `tests/runtime-platform/cases.ps1`: 93/93. `--check-app --all`: 24 apps and samples, 0 with errors.
- `sweep_shadow.sh` over 14 apps' generated code: one benign hit (an app's `ops`, in a function that evaluates nothing of the app's), so no app is miscompiled by the shadowing today. `sweep_warnings.sh` over another app, a third app, one more app and one more app: clean, apart from a stale `piano_keyboard.dil.cpp` left in three gen directories from before maps became `std::map`.

Several probes were trimmed after their first run so the rest of the file could reach clang (the lines dilc refused by design were taken out); what is in the table is reproducible from the files as they stand.

Not looked at again: `.req`, `.qry`, the LSP, HLSL, `--pack-assets` (2026-09-30), and whether the incremental-layout marks are complete (needs the preview's `--check-layout`).

## After the fixes (2026-10-01, same day)

Everything in the table above is fixed but one line, and the probes are kept as
they were: run them again and the "silent" rows are right, the "C++ error" rows
are dilc errors in words. The tools the fixes were made and checked with are in
`../fixes-1001/`; the regression cases are `tests/runtime-platform/cases/*_1001.dil`
(23), `tests/runtime-notify/cases/err_schedule_number.dil` and
`err_cancel_download_real.dil`, and the runtime suite is
`../review1001-dtest.ps1` (6 tests).

| what | now |
|---|---|
| emitter locals hiding property storage | every local and parameter the emitter declares where members are read bare is `dil_*`; `dil_` and the other generated spellings are refused as property, id and function names, by dilc, in words (`check_written_names`, `reserved_beside`). `fixes-1001/check_locals.py` checks the rule over generated code through clang's AST |
| inferred returns and list literals | an int and a real make a real, whichever comes first; `[1, 2.5]` is a `list<real>` |
| `var t = 0; t += real` | a warning, once per local, naming `let t: real` |
| `<=>` on a derived root; `property int a <=> root.b` | both two-way: a property linked to another of the same component (ring and self-link are errors) |
| `Work.download` ids, `Notification.schedule` | ids are ints (app downloads from 2^30); `schedule` takes a `date`, a number is an error naming `scheduleIn` |
| two string literals compared | compared as text |
| `counts["apples"]` | compiles (`map_get`/`map_ptr` take the map's own key type) |
| dilc dying on long or deep input | dilc runs on a 256 MB stack; past 200 nested expressions, 60 nested statements, 5000 links in a chain or 400 in a `?:` chain it says so. Chains are written flat, and an `else if` chain over 100 links as flagged `if`s, so clang (256 brackets) and MSVC (C1061, C1026) take what dilc takes: `stack_depth.ps1 -Clang -Msvc` has only `ok` and `err` |
| `"a\0b"` | kept whole (`std::string("…", n)`) |
| `case` ending in `continue`; base `required` given on the derived root; regex first in a hole; nested quotes in a hole; `list<int>= [1]`; `id:` twice; lone surrogate; one error per character; `../` import cycle; `++n` on the next line; `INT_MIN % -1` | fixed |
| `--argb-colors` reaching merged-in control bodies | the colour order is the file's own (`Expr::css_color`), not the process's |
| `2147483647 + 1` | **not fixed**: still written as is (clang warns) |

Found on the way and fixed: dilc's output was not reproducible (`dedupe()`
sorted elements by address, so poll slots of an app's `app_shell` were
numbered differently run to run); a property named as its component is refused;
`tests/controls-core/cases/err_slot_twice.dil` and `tests/runtime-models-views/cases/ok_readme_stage5.dil`
were stale (they failed before the fixes too).

What the fixes were checked with:

- `fixes-1001/corpus.py`: every dilc command of every app build on disk plus the
  case directories, 3053 inputs; 2953 ok, 100 refused (all cases meant to be), no app file refused.
- `fixes-1001/asm_compare.py before final`: of 1453 distinct app files, 1426
  compile (NDK clang, -O1) to the same assembly as with the dilc before the
  fixes, 7 cannot be compiled alone (headers of their app), 13 differ: 12 of
  an app's by the name of a renamed function-static only, and another app's
  `app_shell` by the slot order the old dilc picked by address.
- `fixes-1001/cxx_check.py`: no clang diagnostic the output before the fixes did not have.
- Every `cases.ps1` (896 cases in 11 suites), `--check-app --all` (24 apps), every
  script of `tests/dil-test.ps1` and its CMake suites, `tests/text-strings`
  screens, `review1001-dtest.ps1`. Failing, and failing before: an app
  `tst_database`, an app `tst_layoutanalyzer` and `tst_syncengine`, the
  deliberate `t3_fail`; `review2-test.ps1`'s "swept from the cache once over"
  passes one run in three (a runtime timing check, no generated code in it).
- APKs of the 5 converted apps and 10 samples, Windows builds of an app,
  notifywork and multiwin, the preview; demo, an app and another app started
  on <serial> (`fixes-1001/shots/`).

`tests/net-req/req-build-dilc.ps1` lists the compiler's sources by hand: `dil_stack.cpp`
was added to it.
