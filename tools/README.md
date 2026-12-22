# tools

The scripts and helpers people (and the build) run by hand: building, previewing, taking
pictures, generating checked-in sources, measuring. **Tests are not kept here** -- they live
in `tests/` (see `tests/README.md`) and run from `tests\dil-test.ps1` / `tests/dil-test.sh`.

What stays here earns its place one of these ways:

- the build, a runner or a CMake project calls it;
- a doc, a README or a source comment tells people to run or read it;
- it regenerates something checked in (icons, tables, vendored sources, test vectors);
- it is the input of something above (a probe app the `build-all-android` scripts build,
  a `.dil` another project includes).

One-off patch scripts, probes that answered their question, screenshots, logs and session
folders are not kept: git history has them. Where a source comment explains a design by
pointing at a script, the script stays.

## Top level

| | |
| --- | --- |
| `preview.ps1`, `preview.sh` | the desktop preview of a sample or project (`dil/cmake/*` call `preview.sh`) |
| `variants.ps1`, `variants.py` | a project's variants, for `build.ps1` / `build.sh` |
| `size-report.ps1` | where an APK's bytes went (sections, features, symbols) |
| `probe-screenshot.ps1` | a solid colour's bounding box in a device screenshot (`docs/TESTING.md`) |
| `window-shot.ps1` | a running app's window to PNG without touching input |

## Platforms

| | |
| --- | --- |
| `android/` | `BundleConfig.json` for AAB builds |
| `windows/` | `build-windows.ps1`, `build-all-*.ps1`, preview/live shots, and `windows-suite.ps1` with its suites (`tests\dil-test.ps1 -Platform windows`) |
| `linux/` | bootstrap, builds, AppImage/APK/AAB packing, the `dtest-*.txt` skip and known-failure tables, `ps1sh.py` (the bash ports of the suites), `dilc-tests.sh`, `net-tests/`, the SPIR-V/HLSL cases |
| `macos/`, `ios/` | bootstrap, builds, shots, simulator helpers, skip tables, the MSL cases |

## Per area

| | |
| --- | --- |
| `docs-guides/` | the guides' own material: step snapshots (`creating-an-app/step1..9`), `release/shipdemo`, probes and snippets the guides quote, the scripts that take their pictures, and the example/link checkers of `docs/dil_controls` |
| `dil-v3/` | `pull-font.ps1` (called by `dil/CMakeLists.txt`) |
| `dil-v12/` | `sign-doc.py` (signs data layouts), `gen_sha512_consts.py` |
| `dil-debugger/` | `fetch_llvm.sh` (the pinned LLDB), the DAP probe, the Android attach recipe -- see its README |
| `dil-tooling/` | `format-sweep.py`, `lint-survey.py`: the formatter and linter over the whole repo |
| `dil-pacing/` | `win_vsync_probe` -- the measurement `docs/PERFORMANCE.md` cites |
| `scene-graph-measure/` | where a full build's time goes (`measure-win.ps1`; README has the results) |
| `materialyou/` | `scheme-check.ps1` (DIL's dynamic colour against Material's Java), Roboto Flex instances, shots |
| `multiwindow/` | `drive.ps1`, `drive-posted.ps1`: drive a running Windows app |
| `notify-work/` | `resolve-fcm.ps1` (`dil/push/fcm_artifacts.txt`) |
| `gaps2/` | `build-proof.ps1` (a `dil/test/proof` suite), `inspect_probe.py` (the live inspector), `edlib.py` |
| `gaps3/` | `h8/layout-tour.ps1` (layout counters, `--check-layout`), `h7/dragout-run.ps1` + its app (drag out with the real mouse) |
| `calculator/`, `cupertino/` | screenshot scripts; `calculator/make-icon.py` |

`tools/materialyou/` is in `.gitignore`: add a new file there with `git add -f`.
