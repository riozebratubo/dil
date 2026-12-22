# docs/STATE_AND_DATA_FLOW.md: the working files

The guide's examples live in `samples/stateguide`. This folder has everything else
made while writing it.

| file | what |
| --- | --- |
| `check.sh` | runs dilc over every `samples/stateguide/ui/*.dil` the way the build does, printing only diagnostics |
| `strip_qstr_holes.py` | drops `dTr()` around strings with `{ }` holes (dilc warns those cannot be translated) |
| `bmp2png.py` | the preview's `--shot` BMP to PNG |
| `fix_control_binding_text.py`, `fix_routed_text.py` | one-off rewrites of the guide after the preview disproved a first draft |
| `form_page.before-debug.dil` | the form page before a debugging label was added |
| `build*.log`, `preview-build*.log` | the Android and preview builds of the sample |
| `shots/` | every preview screenshot taken, with the `--tap` logs; the ones the guide uses are copied to `docs/images/state/` |
| `cases/` | single-file probes, run with `build/dilc/bin/dilc.exe <file> -o <dir> --namespace ui --controls dil/controls --style material` |

## The cases

| case | dilc (2026-10-19) |
| --- | --- |
| `err_binding_cycle.dil` | `error: binding cycle: a -> b -> a` |
| `err_write_in_binding.dil` | `error: 'bump' assigns 'taps', so a binding cannot call it; call it from a handler` |
| `err_link_ring.dil` | `error: these properties are linked with <=> in a ring: ...` |
| `err_link_readonly.dil` | `error: 'b' is computed from other values and cannot be assigned` |
| `ok_link_derived_replaces_binding.dil` | compiles: a plain derived property may be linked (and stops following on the first write back) |
| `err_persist_derived.dil` | `error: 'total' is computed from other values, so a saved one would be overwritten ...` |
| `ok_persist_types.dil` | compiles: persist of a list, a struct and an enum |
| `err_reserved_changed.dil` | `error: 'changed' cannot be the name of a property ...` |
| `ok_watch_pingpong.dil` | compiles; at run time never settles (watchers go eight rounds a frame) |
| `warn_int_local.dil` | the int-local warning |
| `twoway_row_no_index.dil` | **dilc bug**: `for row in xs { CheckBox { checked <=> row.done } }` fails with `unknown name 'index'`; `for row[i] in xs` works |
| `err_log_in_function.dil`, `err_log_in_called_function.dil` | **dilc limit/bug**: `console.log` refused in any function body ("belongs in a handler rather than a binding"), even one only a handler calls; fine in a handler's own body (`ok_log_in_handler.dil`) |
| `ok_native_trace.dil` | the workaround: a native function that logs |
| `ok_keyed_string.dil` | compiles: a `reads(key name)` function keyed by a string |

## Found at run time (preview)

- A binding written where a control is used (`checked: row.done`, `value: page.draft.qty`)
  survives the control's own writes: it is pushed again whenever its source changes
  (`n_boundBox_.set_checked(flag_)` in the holder's flush). Shots:
  `w1.png`, `w2.png`, `form_plus.png`, `form_picked.png`, `fail_rolledback.png`.
- On a page a route creates, `routed()` runs before the page's first recompute, so a
  derived property read there still holds its default (`isNew` was false for
  `itemId == 0`). Shots: `form1.png` (before the fix), `form3.png` (after).
- A CheckDelegate whose text elides draws its indicator about 12 px right of the
  others (`loading_ready.png`, the fifth row).
