# v14 stage 3 — the fragments the stage was assembled from

Kept rather than deleted, the way `stage2-patches/` is: these are the pieces
that were written whole and then spliced into the files that own them, so a
later reader can see each one on its own rather than as a diff.

| file | where it ended up |
|---|---|
| `http_emit.cpp` | the `.http` and curl emitter, appended to `dil/compiler/dil_req_emit.cpp` after `req_emit()` |
| `stage3_tests.cpp` | `test_bodies()`, `test_files()` and `test_progress()`, spliced into `tests/net-req/req_unit_test.cpp` before `test_bits()` |
| `stage3_cases.ps1` | the fourteen bad-`.req` cases added to `tests/net-req/req-error-test.ps1` |

They are not compiled by anything. The files they were spliced into are.
