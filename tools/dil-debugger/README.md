# tools/dil-debugger — the plan's tools

| | |
|---|---|
| `fetch_llvm.sh [version]` | the pinned LLDB (21.1.8) into `dil/third_party/lldb`, with Python 3.10 flat in `bin/` |
| `d0/` | the engine probe: `README.md` (what works and why), `dap_probe.py` (a scripted DAP session; `PROBE_INIT` adds initCommands) |
| `d7/` | the Android attach recipe by hand: `README.md`, `attach_probe.sh <lldb bin> [pkg] [file] [line] [serial]` |

The suites that test this work live with the code and `tests\dil-test.ps1` finds them:
`dil/process/test`, `dil/debugger/dap/test`, `dil/debugger/test` (with
`DILDBG_ANDROID=<serial>` it also runs on a phone). D2's debug-lines check is
`tests/debugger-lines` (`lines-test.ps1`); the two dilc fixes D2 and D6 found are
`err_twoway_ignored.dil` and `ok_combo_visible.dil` in `tests/lang-logic-types/cases`.
