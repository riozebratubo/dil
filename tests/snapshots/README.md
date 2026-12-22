# Recorded behaviour

What DIL does, recorded so that a change shows. The values and pictures were
taken before the rewrites of 2026-12-19; the document records are the
rewritten engine's (2026-12-20). Recorded on Windows (OpenGL); another platform or GPU may differ by
rounding. The pixel records (box shadow, mask, blur, picker square) allow a
difference of 1 for that.

| what | recorded in | checked by |
|---|---|---|
| document layout: page count, lines, page starts, anchors, hit tests, links; 4 page/type sizes and 1 justified | `doc/expected/` | `doc/doc_snapshot.cpp` |
| block positions, lines and anchors of one small case each | `doc/expected/positions.txt` from `doc/positions/cases.txt` | `doc/doc_snapshot.cpp`; the model alone in `tests/doc-flow` |
| pages as pictures | `doc/images/` | `doc/doc_snapshot.cpp` |
| `lighter` / `darker`, MultiEffect's blur radius | `values/expected/` | `values/values_snapshot.cpp` |
| box shadow, mask threshold, blur and picker square pixels | `values/expected/`, `values/images/` | `values/values_snapshot.cpp` |
| the Material 2 style's controls, to compare by eye | `images/material2-before/` | nothing |

Text is in git. The `images/` folders are not: they exist only where they were
recorded, and a picture with no file to compare with passes.

```powershell
.\tests\dil-test.ps1 -Suites tests\snapshots
```

To record again, on purpose, run a built suite with `-update-goldens`
(`build\dt-tests-snapshots\Release\*_snapshot.exe`). A failing comparison leaves
what it got under `images/actual*/`.

## Inputs

- `doc/samples/`: written for these tests, one file per area of the engine.
- `doc/probes/`: one input per tag and property (2026-12-20), every page pictured.
  `python doc/sheet.py out.png doc/images/probes/lists.a` puts them side by side.
- `doc/books-local/`: five more books (`python -I doc/fetch_books.py`), with
  their records in `doc/expected/books-local/`; both stay out of git. The test
  `books_local` takes about 4.5 minutes on the engine of 2026-12-20.
- `doc/books/`: chapters of three Standard Ebooks editions (public domain text,
  their work released CC0): *Alice's Adventures in Wonderland*, *Flatland*, *The
  Importance of Being Earnest*. Made by `doc/extract_book.py` from the EPUBs;
  pictures are not kept, only their sizes (`images.txt`).

The screenshots came from `tools/docs-guides/dil-controls/shoot.ps1`,
`tools/mobile-controls/run-all.ps1` and `tools/date-picker/run-all.ps1`.
