# tests/qry-docs

Checks for the examples in `docs/qry/`. Each `.qry` here holds examples copied from the
documentation, so that `dilc --check` (analysis only, nothing written) can confirm they
are valid:

    build/dilc-host/dilc.exe --check tests/qry-docs/overview.qry     # 01-overview.md
    build/dilc-host/dilc.exe --check tests/qry-docs/quickref.qry     # QUICK_REFERENCE.md, chapters 5-7
    build/dilc-host/dilc.exe --check tests/qry-docs/entities.qry     # the plan: boxed, set order, list T, map K -> V
    build/dilc-host/dilc.exe --check tests/qry-docs/negative.qry     # must FAIL: 2 errors
    build/dilc-host/dilc.exe --dump-qry tests/qry-docs/quickref.qry  # how each block resolved

`negative.qry` makes sure `--check` really reports `.qry` errors: an unknown column, and
a keyless delete with no `where`.

Checked 2026-10-17: overview and quickref clean (exit 0), negative 2 errors (exit 1).
Checked again after the plan (2026-10-17): overview, quickref and entities clean,
negative 2 errors.
