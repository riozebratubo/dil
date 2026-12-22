# docs/TASKBAR_PROGRESS.md: the working files

| file | what |
| --- | --- |
| `check.sh` | compiles every example the guide shows: `cases/ok_*.dil` must compile with `--module taskbar`, `cases/err_*.dil` must fail (their errors are what the guide quotes), `ok_copy_job.dil` without the module must give the "add TASKBAR_PROGRESS" error, and `cpp_worker.cpp` is syntax-checked with clang (nothing built) |
| `cases/ok_copy_job.dil` | section 3, a first bar |
| `cases/ok_pause_error.dil` | section 4, paused and failed |
| `cases/ok_windows.dil` | section 6, an independent Window's own bar |
| `cases/ok_available.dil` | section 7, `available()` in a binding |
| `cases/err_in_binding.dil`, `cases/err_misspelt.dil`, `cases/ok_on_changed.dil` | section 10, mistakes (and the onDoneChanged way that works) |
| `cpp_worker.cpp` | section 5, from C++ |

The picture, `docs/images/taskbar_progress/windows-states.png`, was taken with
`tests/regress/taskbar-1122/taskbar-drive.ps1` (posted clicks into
`samples/taskbarprogress`, the taskbar captured after each) and `crop-bars.ps1`.

`sh tools/docs-guides/taskbar-progress/check.sh` passed on 2026-11-22.
