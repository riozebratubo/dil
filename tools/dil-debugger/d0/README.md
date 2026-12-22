# D0 — engine probe

Run on 2026-10-09, first against LLVM 20.1.8's `lldb-dap`, then 21.1.8, which is
now the pinned version (`tools/dil-debugger/fetch_llvm.sh` → `dil/third_party/lldb/`;
20.1.8 is kept in `dil/third_party/lldb-20.1.8/` to compare). **Outcome: pin 21.1.8**
(the user re-answered Q1 after the findings below).

## Getting a working lldb-dap

- The official `clang+llvm-20.1.8-x86_64-pc-windows-msvc.tar.xz` has `lldb-dap.exe`
  and `liblldb.dll`. `liblldb.dll` imports **python310.dll**. Without it nothing
  starts ("error while loading shared libraries").
- The fix is the official embeddable Python 3.10.11, laid out **flat in `bin/`**
  (DLL, `.pyd` files, `python310.zip`). If it sits in a `python/` subfolder,
  `import lldb` fails on `uuid` because `DLLs` isn't on the path.
- `lldb.exe --batch -o "script ..."` prints nothing from Python on stdout in
  batch mode. Writing to a file shows it works (3.10.11, `lldb.SBDebugger`).

## Recipe 1 — Windows, clang-cl (works)

Build: `build.ps1 samples\calculator -Platform windows -Debug`.

- **PDB alone does not work with LLDB 20.** LLDB's NativePDB reader reports
  `Class 'dil::Panel' has a base class 'dil::Item' which does not have a complete
  definition`, though `llvm-pdbutil dump -types` shows the full `dil::Item` record
  (0xB637, 352 bytes). `lldb.exe` survives it. `lldb-dap` dies on the first
  breakpoint (`setBreakpoints`, `setFunctionBreakpoints`, even `preRunCommands`)
  with `c0000409 FAST_FAIL_INVALID_ARG` inside liblldb (`cdb-crash.txt`).
  `-fstandalone-debug` does not change that.
- **The fix is DWARF beside CodeView**: `/Z7 /clang:-gdwarf` and `/DEBUG:FULL /DEBUG:DWARF`.
  The exe carries `.debug_*` sections (88 MB for the calculator) that LLDB reads,
  and the PDB stays for Visual Studio. With that, `dap_probe.py`
  (`transcript-clang.jsonl`) showed:
  - `setBreakpoints calc_key.dil:233` → verified, column 13;
  - the stop is in `ui::CalcKey::flush` at `calc_key.dil:233`, with callers in
    `calc_key.dil.cpp` / `calculator.dil.cpp` / `dil_app_win32.cpp`;
  - locals `this`, `c`, `level`, `due`;
  - `next` → `calc_key.dil:234`.
- Limits seen:
  - `std::string` members (MSVC STL) show "summary string parsing error". LLDB 20
    has no MSVC STL formatters, so D3's `dil_lldb.py` supplies them.
  - The Globals scope is every `CalcKey_g::kM*` mask (D8 hides them).
  - `self`/`p_x` only exist in handler frames.

## Recipe 2 — Windows, MSVC (Q8)

Build: `build.ps1 ... -Debug -Compiler msvc` (PDB only: cl.exe cannot write DWARF).
- `lldb-dap` 20.1.8 dies exactly as in the clang PDB case (`transcript-msvc.jsonl`).
- `lldb-dap` **21.1.8 works** (`transcript-msvc-lldb21.jsonl`):
  - the breakpoint on `calc_key.dil:233` stops, and `next` → 234;
  - `this->label_` reads `"AC"` (21 formats MSVC `std::string`).
- Limits that remain on PDB: the incomplete-type errors still come as `output`
  events (`dil::Item`, `dil::Copies<...>`, some STL internals), so variables of
  those types don't expand. Function names are MSVC-decorated
  (`private: void __cdecl ui::CalcKey::flush(...)`). DILdbg shortens them from
  the `.dilmap` (D8).
- clang builds therefore keep DWARF beside the PDB even on 21: they show every
  DIL type whole.

## Recipe 3 — Android (the user runs this on the phone)

See `../d7/README.md`.

## Files

- `dap_probe.py` — the scripted transcript: launch, breakpoint, stack, scopes,
  variables, evaluate, next, terminate.
- `dap_variants.py` — request orders tried while hunting the crash.
- `make_dap_input.py` + `cdb-crash.txt` — lldb-dap under cdb with a framed stdin.
- `hello.c` — the smallest target: lldb-dap is fine there, so the crash is DIL's
  debug info meeting NativePDB.
- `transcript-*.jsonl` — recorded transcripts, replayed by D5's fake adapter.
