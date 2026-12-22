# The scripts that wrote the plan

One-off Python edits, kept rather than thrown away: each one applied a piece of stage 2
(mapped json results) to a file that already existed, in the order below. They are
history, not a build step — they will not apply twice, and nothing runs them.

Run from the repository root, as `python tests/net-req/stage2-patches/<name>.py`.

| order | script | what it did |
|---|---|---|
| 1 | `patch_parser.py` | the `result json …` grammar and the member tree in `dil_req_parser.cpp` |
| 2 | `patch_sema.py` | `use` carrying a result, and every check a mapping needs |
| 3 | `patch_dump.py` | the result, printed back by `--dump-req` |
| 4 | `patch_emit.py` `patch_emit2.py` `patch_emit3.py` | the emitter, in three passes: the mapping functions, the header and the sends, then the per-block worker step |
| 5 | `patch_fake.py` | `/json/<name>` in `tests/net-core/net_fake_backend.h` |
| 6 | `patch_req_test.py` `patch_test.py` `patch_script.py` | the .req, the unit test and its build line |
| 7 | `patch_errors.py` | fifteen more bad .req files and the message each gets |
| 8 | `patch_reqapp.py` `patch_appbuild.py` | the Android build check, and both directions of the symbol split |
| 9 | `patch_plan.py` `patch_roadmap.py` | the plan and ROADMAP |

A handful of smaller edits went in through `python - <<'PY'` at the shell and are not
here; the files themselves are the record of those.
