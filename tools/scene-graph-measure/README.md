# Scene-graph question: where a full build's time goes (2026-10-20)

Would a retained scene graph make DIL faster? These tools split a full
build into its steps so the question can be answered with numbers.

- `phase_marks.py` added `dil::phase_mark()` to dilc's emitted `build()` and to the
  win32 host. `android_phases.py` did the same for the Android host. Runtime:
  `PhaseTimes`, `LayoutTimer`, `phase_*` in dil.h/dil.cpp, with timers in
  `Item::measure`, `Item::arrange_to`, `route_input` and `dil::end`.
- Force modes: Windows `DIL_FORCE_BUILD=N`, Android `setprop debug.dil.force N`.
  1 = every frame built (caches kept), 2 = and drawn whole, 3 = and every layout
  and recording thrown away first (a build from scratch).
- `measure-win.ps1 -Exe ... -Mode N` launches the app, runs it and greps the log.
  It sends no input.
- Phone: `setprop debug.dil.frames 1`, `setprop debug.dil.force N`, `logcat -s dilframe`.

Raw logs are in `build/scene-graph-measure/` (`win-mode*.txt`, `phone-mode*.txt`).

## Results (an app)

Times are ms per build.

| | Windows, profiles screen, nothing changed | Windows, from scratch | Phone, roaster screen, nothing changed | Phone, from scratch |
|---|---|---|---|---|
| whole build | 1.1 | 2.8 | 3.1 | 5.4 |
| sync (binding recompute) | 0.43 | 0.34 | 1.2–1.3 | 1.4 |
| tick (ticks, timers, scroll poll, 2nd update) | 0.33 | 0.48 | 0.73 | 0.9 |
| later (callLater + `dil_pending_` tree walk) | 0.17 | 0.14 | 0.50 | 0.50 |
| deferred, anims, changed, geo, host | ~0.15 | ~0.12 | ~0.45 | ~0.6 |
| render (paint) | 0.09 | 1.65 | 0.11 | 2.0 |
| layout (inside sync and tick) | 0.004 | 0.22 | 0.003 | 0.1 |
| damage hash (host, after the build) | 0.10 | 0.08 | 0.10 | 0.11 |
| GPU submit | 0.02 | 0.02 | ≤0.26 | ≤0.18 |

When nothing changed, about 90% of a build is spent finding that out: walking every
component's bindings and pending checks. Painting is already cheap because the
caches replay.
