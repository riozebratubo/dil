<#
.SYNOPSIS
    One entry point for every dil/test suite in the repo.

.DESCRIPTION
    Finds every CMakeLists.txt that calls dil_add_test() (a plain Glob + grep,
    not a hand-kept list, so stage T6-T11 migrations need no edit here),
    configures and builds each as its own desktop project under
    build\dt-<name>, runs `ctest -L dil` in it, and folds in the handful of
    suites that build with a raw cl.exe of their own instead of CMake
    (dil/test/proof/harness-selftest.ps1 and the *-dtest.ps1 proofs from
    T2/T3/T4 -- $ScriptSuites below; add a line there as T6-T11 add more of
    this shape). One table at the end, one process exit code: the number of
    suites that failed.

    -Device additionally cross-builds each CMake suite's own dil_add_test()
    targets for arm64 and runs them on the phone through
    tests\dil-test-device.ps1 -- a plain executable's own suites only; a
    suite built through dil_android_test_apk() (JNI, grab()) is its own APK
    and is not driven from here (build.ps1 -Project ... -Install, by hand).
    Running against a real device is the user's own step, same as everywhere
    else in this project: this script is for someone to run, not something
    this session runs against your phone on its own.

.EXAMPLE
    .\tests\dil-test.ps1
    .\tests\dil-test.ps1 -Filter an app
    .\tests\dil-test.ps1 -Suites dil\test\selftest,dil\test\proof\t4
    .\tests\dil-test.ps1 -Device -Serial <serial>
    .\tests\dil-test.ps1 -Jobs 6 -Verbose

.NOTES
    Suites run side by side (-Jobs caps how many), each in a process of its
    own with its output in build\dt-logs\<suite>.log; the console gets one
    line per finished suite, the tail of the log for a failure, and the
    totals. -Verbose then runs each failed suite again, alone and in the
    foreground, with its whole output on the console: a suite that passes
    alone but failed beside the others is a clash between suites, not a bug
    in the code under test. Suites in $SerialSuites (fixed ports) never run at
    the same time as each other. Before any suite starts, dilc is built once
    (build\dil-framework, and req-build-dilc.ps1's host dilc when a selected
    suite uses it); CMake suites are configured with DIL_PREBUILT_DILC=ON so
    none rebuilds it under the others.


    DIL Test (final sweep) made this script the one place that
    runs everything dil/test knows about, desktop-side: every CMake
    dil_add_test() project plus all 53 raw-cl.exe *-dtest.ps1 scripts T2-T11
    added (see $ScriptSuites below). Three groups of older per-version
    scripts are deliberately NOT called from here, because they check
    something dil/test doesn't or because dil/test doesn't reach them yet:

    - Compiler-diagnostics runners, over .dil/.req fixtures, not an app or a
      dil::test::Screen: cases.ps1 (v2.3, v2.5, v4's stage1-cases.ps1, v5,
      v6, v7, v8, v9, v10, v11) and v14's req-error-test.ps1. DIL Test's
      own text calls these out by name as staying exactly as they are.
    - Doc and build tooling with nothing to port: doc-examples.ps1 and
      show-failing-examples.ps1 (v11), gen-controls.ps1 (v10, which every
      *-dtest.ps1 above already calls itself), build-dilc.ps1 (v9),
      req-build-dilc.ps1/req-app-build.ps1 (v14), memory-audit.ps1/
      sample-stacks.ps1 (v11), panel-click.ps1/panel-drive.ps1/
      bmp-to-png.ps1 (v13), pull-font.ps1/inspect-test.ps1/reload-test.ps1/
      msvc-syntax-check.ps1 (v3), pacing.ps1/startup-pacing.ps1 (v7).
    - Device-only scripts, which stay their own entry points the same way
      tests\dil-test-device.ps1 (this script's own -Device flag) does:
      device.ps1 (v7), device-stage3.ps1 (v11), install-as.ps1 (v13).
    - The seven -probe files T9 looked at and left manual (only two,
      flow-probe/stack-probe, gained a real *-dtest.ps1 above -- see
      DIL Test's notes): screen-test.ps1 (v10) is still how a person
      runs gallery-probe.cpp/split-probe.cpp/swipe-probe.cpp by hand,
      sample-test.ps1 -Probe (v11) still runs notes-probe.cpp, and
      controls-test.ps1 (v11) still runs rep-probe.cpp's timing, none of
      which fit a pass/fail suite.

    Every OTHER old per-version driver -- the *-test.ps1/all-suites.ps1/
    screen-test.ps1/runtime-test.ps1 scripts that used to be the only way to
    run a now-ported harness -- is superseded for day-to-day testing by the
    *-dtest.ps1 this script already runs, and is kept unmodified beside its
    port per the intermediary-artifacts policy: still buildable and
    comparable by hand, just no longer this script's job to re-run every
    time.
#>
[CmdletBinding()]
param(
    # A substring against each suite's directory, or a ctest -R regex applied
    # within a CMake suite; both use the same value.
    [string] $Filter,

    # Restrict to these CMake-suite directories (relative to the repo root);
    # default is every dil_add_test()-using CMakeLists.txt found.
    [string[]] $Suites,

    [switch] $Device,
    [string] $Serial = $env:ANDROID_SERIAL,

    [switch] $Rebuild,

    # How many suites run at the same time; 0 (the default) starts them all at
    # once, 1 runs them one after another. Each suite's own build already uses
    # every core (cl /MP, msbuild /m), so a cap mainly bounds memory.
    [int] $Jobs = 0,

    # 'windows' runs the Windows suites instead: the shipping
    # host and Direct3D 11 -- tools\windows\windows-suite.ps1; -Rebuild also builds
    # the apps first.
    [ValidateSet('desktop', 'windows')]
    [string] $Platform = 'desktop'
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot

if ($Platform -eq 'windows') {
    & (Join-Path $root 'tools\windows\windows-suite.ps1') -Build:$Rebuild
    exit $LASTEXITCODE
}

# Suites that build with their own raw cl.exe, not through
# dil_add_test()'s CMake path -- see each script's own header for why. Add a
# line here when a future stage ports one more of these; dropping one that a
# later stage folds into a CMake project is just deleting its line.
#
# T11 (final sweep) folded in every *-dtest.ps1 stage T6-T10 (and T11 itself)
# added beside this original five -- one line per script, found with
# `Get-ChildItem -Recurse -Filter *-dtest.ps1`, every one of which already
# accepts -Quiet the way this loop calls it.
$ScriptSuites = @(
    'dil\test\proof\harness-selftest.ps1',

    # T2/T3 proofs.
    'tests\runtime-platform\backchain-dtest.ps1',
    'tests\runtime-models-views\chooser-dtest.ps1',
    'tests\runtime-models-views\pathview-dtest.ps1',
    'tests\net-req\req-element-dtest.ps1',

    # T6: v2.3-v6.
    'tests\runtime-png\png-dtest.ps1',
    'tests\runtime-anim\anim-dtest.ps1',
    'tests\runtime-layout\layout-dtest.ps1',
    'tests\runtime-input\input-dtest.ps1',
    'tests\runtime-input\text-dtest.ps1',

    # T7: v7-v8.
    'tests\runtime-visuals\async-dtest.ps1',
    'tests\runtime-visuals\gif-dtest.ps1',
    'tests\runtime-visuals\jpeg-dtest.ps1',
    'tests\runtime-visuals\path-dtest.ps1',
    'tests\runtime-anim-states\anim-elements-dtest.ps1',
    'tests\runtime-anim-states\layout-anim-dtest.ps1',
    'tests\runtime-anim-states\states-dtest.ps1',
    'tests\runtime-anim-states\view-dtest.ps1',

    # T8: v9 (models and views).
    'tests\runtime-models-views\blocks-dtest.ps1',
    'tests\runtime-models-views\created-dtest.ps1',
    'tests\runtime-models-views\models-dtest.ps1',
    'tests\runtime-models-views\views-dtest.ps1',
    'tests\runtime-models-views\stage5-dtest.ps1',
    'tests\runtime-models-views\table-dtest.ps1',
    'tests\runtime-models-views\tree-dtest.ps1',
    'tests\runtime-models-views\pathview-runtime-dtest.ps1',
    'tests\runtime-models-views\queue-runtime-dtest.ps1',
    'tests\runtime-models-views\sortfilter-runtime-dtest.ps1',
    'tests\runtime-models-views\table-runtime-dtest.ps1',
    'tests\runtime-models-views\tree-runtime-dtest.ps1',
    'tests\runtime-models-views\view-runtime-dtest.ps1',

    # T9: v10-v11 (controls, i18n, platform).
    'tests\controls-core\basic-dtest.ps1',
    'tests\controls-core\calendar-dtest.ps1',
    'tests\controls-core\controls-dtest.ps1',
    'tests\controls-core\icon-dtest.ps1',
    'tests\controls-core\keyboard-dtest.ps1',
    'tests\controls-core\nav-dtest.ps1',
    'tests\controls-core\overlay-dtest.ps1',
    'tests\controls-core\signals-dtest.ps1',
    'tests\controls-core\text-dtest.ps1',
    'tests\runtime-platform\i18n-catalog-dtest.ps1',
    'tests\runtime-platform\i18n-unit-dtest.ps1',
    'tests\runtime-platform\idle-dtest.ps1',
    'tests\runtime-platform\notes-sample-dtest.ps1',
    'tests\runtime-platform\paint-cache-dtest.ps1',
    'tests\runtime-platform\platform-dtest.ps1',

    # T10: v13-v14 (net, json, req).
    'tests\net-core\json-unit-dtest.ps1',
    'tests\net-core\net-unit-dtest.ps1',
    'tests\net-core\net-win32-dtest.ps1',
    'tests\net-req\req-live-dtest.ps1',
    'tests\net-req\req-unit-dtest.ps1',
    'tests\net-req\scroll-runtime-dtest.ps1',
    'tests\net-req\gesture-probe-dtest.ps1',

    # T11: the two of v10's seven manual probes that turned out to have a
    # real yes/no verdict once looked at again (flow-probe.cpp / stack-
    # probe.cpp's own printed lines) -- see DIL Test's notes for why
    # the other five (gallery, split, swipe, notes, rep) stay manual.
    'tests\controls-core\flow-dtest.ps1',
    'tests\controls-core\stack-dtest.ps1',

    # The .qry layer, written as a dil::test program from the start.
    'tests\qry-core\qry-unit-dtest.ps1',

    # Rows into entities, mapping, the statement cache.
    'tests\qry-core\qry-map-dtest.ps1',

    # Statements dilc writes (select, insert, upsert, update, delete).
    'tests\qry-core\qry-gen-dtest.ps1',

    # Per-thread connections, the database worker, `into model`.
    'tests\qry-core\qry-async-dtest.ps1',

    # Streamed JSON, cookie jars and the public suffix list, the
    # HTTP cache, proxy authentication (DIL's own and WinHTTP's), WebSocket
    # (DIL's framing and WinHTTP's), the WebSocket element, and the proof that
    # a wrong pin sends nothing. The ones with a server start it themselves
    # (Python, on 127.0.0.1).
    'tests\net-http\json-stream-test.ps1',
    'tests\net-http\cookies-test.ps1',
    'tests\net-http\cache-test.ps1',
    'tests\net-http\proxy-test.ps1',
    'tests\net-http\winhttp-proxy-test.ps1',
    'tests\net-http\ws-test.ps1',
    'tests\net-http\ws-element-test.ps1',
    'tests\net-http\pin-leak-test.ps1'
)

# Script suites that must not run at the same time as each other: they start
# local servers on fixed ports (proxy-test, winhttp-proxy-test and ws-test all
# use 18180-18185; ws-test and ws-element-test both use 18190). They still run
# beside every other suite, just one of these at a time. Add a suite here when
# it binds a fixed port or writes a fixed path outside its own build folder.
$SerialSuites = @(
    'tests\net-http\proxy-test.ps1',
    'tests\net-http\winhttp-proxy-test.ps1',
    'tests\net-http\ws-test.ps1',
    'tests\net-http\ws-element-test.ps1'
)

$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs      = & $vswhere -latest -products * -property installationPath
$cmakeBin = Join-Path $vs 'Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin'
$cmake    = Join-Path $cmakeBin 'cmake.exe'
$ctest    = Join-Path $cmakeBin 'ctest.exe'
if (-not (Test-Path $cmake)) { throw "no cmake at $cmake" }

# ---------------------------------------------------------------------------
# Discover every dil_add_test() CMake project.
# ---------------------------------------------------------------------------
function Test-CallsDilAddTest([string] $path) {
    # A comment mentioning dil_add_test( (dil/CMakeLists.txt's own doc comment
    # does) must not count as a project that has one; only a line whose first
    # non-blank character isn't '#' can.
    foreach ($line in Get-Content $path) {
        if ($line.TrimStart() -match '^[^#]*\bdil_add_test\s*\(') { return $true }
    }
    return $false
}

$cmakeSuiteDirs = Get-ChildItem -Path $root -Recurse -Filter 'CMakeLists.txt' -File |
    Where-Object { $_.FullName -notmatch '\\build\\' } |
    Where-Object { Test-CallsDilAddTest $_.FullName } |
    ForEach-Object { $_.DirectoryName }

if ($Suites) {
    $want = $Suites | ForEach-Object { (Resolve-Path -LiteralPath $_).Path }
    $cmakeSuiteDirs = $cmakeSuiteDirs | Where-Object { $want -contains $_ }
} elseif ($Filter) {
    $cmakeSuiteDirs = $cmakeSuiteDirs | Where-Object { $_ -match [regex]::Escape($Filter) }
}

Write-Host "cmake suites: $($cmakeSuiteDirs.Count)"
$cmakeSuiteDirs | ForEach-Object { Write-Host "  $($_.Substring($root.Length + 1))" }
Write-Host ''

$rows = New-Object System.Collections.Generic.List[object]

# The PowerShell running this script (powershell.exe or pwsh), for the script suites below.
$psExe = (Get-Process -Id $PID).Path

foreach ($dir in $cmakeSuiteDirs) {
    $rel  = $dir.Substring($root.Length + 1)
    $key  = ($rel -replace '[\\/]', '-')
    $work = Join-Path $root "build\dt-$key"
    if ($Rebuild -and (Test-Path $work)) { Remove-Item -Recurse -Force $work }

    # Suites for another platform's backends say so on their first line --
    # `# dil-test: linux-only` (D-Bus, BlueZ, Vulkan on the sysroot; tests/dil-test.sh
    # runs them) or `macos-only` (Cocoa, CoreBluetooth; they need a Mac to build).
    $only = (Get-Content (Join-Path $dir 'CMakeLists.txt') -TotalCount 1) -match '^#\s*dil-test:\s*(\w+)-only'
    if ($only -and $Matches[1] -ne 'windows') {
        $rows.Add([pscustomobject]@{ Suite = $rel; Result = "skipped ($($Matches[1])-only)"; Passed = 0; Failed = 0 })
        continue
    }

    Write-Host "=== $rel (desktop) ===" -ForegroundColor Cyan
    & $cmake -S $dir -B $work -A x64 | Out-Null
    if ($LASTEXITCODE -ne 0) { $rows.Add([pscustomobject]@{ Suite = $rel; Result = 'configure failed'; Passed = 0; Failed = 1 }); continue }

    $ErrorActionPreference = 'Continue'
    $buildOut = & $cmake --build $work --config Release --parallel -- /nologo /verbosity:minimal 2>&1
    $ErrorActionPreference = 'Stop'
    if ($LASTEXITCODE -ne 0) {
        $buildOut | Where-Object { "$_" -match 'error C|error LNK|fatal error|error MSB' } |
            Select-Object -First 40 | ForEach-Object { Write-Host $_ }
        $rows.Add([pscustomobject]@{ Suite = $rel; Result = 'build failed'; Passed = 0; Failed = 1 })
        continue
    }

    $ctestArgs = @('--test-dir', $work, '-C', 'Release', '-L', 'dil')
    if ($Filter) { $ctestArgs += @('-R', $Filter) }
    # ctest reports a failed test on stderr ("Errors while running CTest"), which
    # under 'Stop' would end the whole sweep: count it below instead.
    $ErrorActionPreference = 'Continue'
    $ctestOut = & $ctest @ctestArgs 2>&1
    $ErrorActionPreference = 'Stop'
    $ctestOut | ForEach-Object { Write-Host "$_" }
    $m = $ctestOut | Select-String '(\d+)% tests passed, (\d+) tests failed out of (\d+)' | Select-Object -Last 1
    if ($m) {
        $failed = [int]$m.Matches[0].Groups[2].Value
        $total  = [int]$m.Matches[0].Groups[3].Value
        $rows.Add([pscustomobject]@{ Suite = $rel; Result = 'ran'; Passed = ($total - $failed); Failed = $failed })
    } else {
        $rows.Add([pscustomobject]@{ Suite = $rel; Result = 'no tests matched'; Passed = 0; Failed = 0 })
    }

    if ($Device) {
        $names = [regex]::Matches((Get-Content -Raw (Join-Path $dir 'CMakeLists.txt')), 'dil_add_test\(\s*(\S+)') |
            ForEach-Object { $_.Groups[1].Value }
        foreach ($n in $names) {
            Write-Host "--- $rel :: $n (device) ---" -ForegroundColor DarkCyan
            & (Join-Path $root 'tests\dil-test-device.ps1') -Project $dir -Target $n -Serial $Serial
            $rows.Add([pscustomobject]@{ Suite = "$rel :: $n"; Result = 'device'; Passed = 0; Failed = [Math]::Max($LASTEXITCODE, 0) })
        }
    }
    Write-Host ''
}

# ---------------------------------------------------------------------------
# The raw-cl.exe suites.
# ---------------------------------------------------------------------------
foreach ($rel in $ScriptSuites) {
    if ($Filter -and $rel -notmatch [regex]::Escape($Filter)) { continue }
    if ($Suites -and -not ($Suites | Where-Object { $rel -match [regex]::Escape($_) })) { continue }
    $path = Join-Path $root $rel
    if (-not (Test-Path $path)) {
        $rows.Add([pscustomobject]@{ Suite = $rel; Result = 'missing script'; Passed = 0; Failed = 1 })
        continue
    }
    Write-Host "=== $rel ===" -ForegroundColor Cyan
    # Each suite runs in a PowerShell of its own, as it does when run by hand. In
    # the same process its output is captured, and Windows PowerShell then turns
    # any stderr line of a tool it runs (dilc's warnings, its icon count) into an
    # error that the suite's own 'Stop' throws on. A suite that fails (a build
    # that failed, a server that did not start) is one failed row, not the end
    # of the sweep.
    $ErrorActionPreference = 'Continue'
    try {
        $out  = & $psExe -NoProfile -ExecutionPolicy Bypass -File $path -Quiet 2>&1
        $code = $LASTEXITCODE
    } catch {
        $out  = @("$_")
        $code = 1
    }
    $ErrorActionPreference = 'Stop'
    $out | ForEach-Object { Write-Host "$_" }
    $totals = $out | Select-String 'Totals: (\d+) passed, (\d+) failed' | Select-Object -Last 1
    if ($totals) {
        $rows.Add([pscustomobject]@{ Suite = $rel; Result = 'ran'
            Passed = [int]$totals.Matches[0].Groups[1].Value; Failed = [int]$totals.Matches[0].Groups[2].Value })
    } else {
        $rows.Add([pscustomobject]@{ Suite = $rel; Result = if ($code -eq 0) { 'ran (exit 0)' } else { 'failed' }
            Passed = 0; Failed = [Math]::Max($code, 0) })
    }
    Write-Host ''
}

Write-Host '=== summary ===' -ForegroundColor Cyan
# Format-Table -AutoSize measures the host's window width, which a
# non-interactive/redirected run (this script is often piped to a log) has
# none of -- it then silently prints nothing at all. Out-String -Width forces
# a wide render regardless.
($rows | Format-Table -AutoSize | Out-String -Width 200) -split "`r?`n" | ForEach-Object { Write-Host $_ }
$totalFailed = ($rows | Measure-Object -Property Failed -Sum).Sum
exit ([Math]::Min([int]$totalFailed, 127))
