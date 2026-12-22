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
$root = (Resolve-Path (Join-Path $PSScriptRoot '..\..\..')).Path
# powershell -File hands a comma list over as one string.
$Suites = @($Suites | ForEach-Object { $_ -split ',' } | Where-Object { $_ })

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
    'tests\harness\parallel\fail-probe.ps1',
    'dil\test\proof\harness-selftest.ps1'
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

# -Verbose is the common parameter [CmdletBinding()] gives this script: here it
# means "run the failed suites again, in the foreground", not Write-Verbose
# chatter from the cmdlets below.
$verboseRun = [bool]$PSBoundParameters['Verbose']
$VerbosePreference = 'SilentlyContinue'

# The PowerShell running this script (powershell.exe or pwsh), for the suites' own processes.
$psExe = (Get-Process -Id $PID).Path
$logs  = Join-Path $root 'build\dt-logs'
New-Item -ItemType Directory -Force -Path $logs | Out-Null

$rows = New-Object System.Collections.Generic.List[object]
function Add-Row([string] $suite, [string] $result, [int] $passed, [int] $failed, [double] $seconds = 0, [string] $log = '') {
    $row = [pscustomobject]@{ Suite = $suite; Result = $result; Passed = $passed; Failed = $failed
        Seconds = [Math]::Round($seconds, 1); Rerun = ''; Log = $log }
    $rows.Add($row)
    return $row
}

# ---------------------------------------------------------------------------
# What to run: one job per suite, each a PowerShell of its own.
# ---------------------------------------------------------------------------
# A script suite runs in a PowerShell of its own, as it does when run by hand.
# In this process its output would be captured, and Windows PowerShell then
# turns any stderr line of a tool it runs (dilc's warnings, its icon count) into
# an error that the suite's own 'Stop' throws on. A CMake suite runs through
# tests\harness\cmake-suite.ps1 the same way.
$jobList = New-Object System.Collections.Generic.List[object]
$needHostDilc = $false

foreach ($dir in $cmakeSuiteDirs) {
    $rel  = $dir.Substring($root.Length + 1)
    $key  = ($rel -replace '[\\/]', '-')

    # Suites for another platform's backends say so on their first line --
    # `# dil-test: linux-only` (D-Bus, BlueZ, Vulkan on the sysroot; tests/dil-test.sh
    # runs them) or `macos-only` (Cocoa, CoreBluetooth; they need a Mac to build).
    $only = (Get-Content (Join-Path $dir 'CMakeLists.txt') -TotalCount 1) -match '^#\s*dil-test:\s*(\w+)-only'
    if ($only -and $Matches[1] -ne 'windows') {
        Add-Row $rel "skipped ($($Matches[1])-only)" 0 0 | Out-Null
        continue
    }

    $argv = @((Join-Path $root 'tests\harness\cmake-suite.ps1'), '-Dir', $dir, '-Work', (Join-Path $root "build\dt-$key"))
    if ($Filter) { $argv += @('-Filter', $Filter) }
    $jobList.Add([pscustomobject]@{ Suite = $rel; Kind = 'cmake'; Dir = $dir; Lane = ''
        Log = (Join-Path $logs "$key.log"); Argv = ($argv + @(if ($Rebuild) { '-Rebuild' })); RerunArgv = $argv })
}

foreach ($rel in $ScriptSuites) {
    if ($Filter -and $rel -notmatch [regex]::Escape($Filter)) { continue }
    if ($Suites -and -not ($Suites | Where-Object { $rel -match [regex]::Escape($_) })) { continue }
    $path = Join-Path $root $rel
    if (-not (Test-Path $path)) {
        Add-Row $rel 'missing script' 0 1 | Out-Null
        continue
    }
    $argv = @($path)
    # The host dilc (build\dilc-host) is built once below, not by each suite at the same time.
    if ((Get-Content -Raw $path) -match '\[switch\]\s*\$NoBuildDilc') { $argv += '-NoBuildDilc'; $needHostDilc = $true }
    $jobList.Add([pscustomobject]@{ Suite = $rel; Kind = 'script'; Dir = ''
        Lane = $(if ($SerialSuites -contains $rel) { 'serial' } else { '' })
        Log = (Join-Path $logs (($rel -replace '[\\/]', '-') -replace '\.ps1$', '.log'))
        Argv = ($argv + '-Quiet'); RerunArgv = $argv })
}

# ---------------------------------------------------------------------------
# dilc, once, before any suite starts (see DIL_PREBUILT_DILC in dil/CMakeLists.txt).
# ---------------------------------------------------------------------------
# dil/CMakeLists.txt on its own is a project that builds nothing but dilc, at the
# build\dilc every app and suite shares; the script suites use it as it is.
if ($jobList.Count) {
    $prepLog = Join-Path $logs 'prep-dilc.log'
    Write-Host "building dilc (log: $prepLog)"
    $fwWork = Join-Path $root 'build\dil-framework'
    $ErrorActionPreference = 'Continue'
    $prep = @(& $cmake -S (Join-Path $root 'dil') -B $fwWork 2>&1)
    $ok = $LASTEXITCODE -eq 0
    if ($ok) {
        $prep += @(& $cmake --build $fwWork --config Release --parallel 2>&1)
        $ok = $LASTEXITCODE -eq 0
    }
    if ($ok -and $needHostDilc) {
        $prep += @(& $psExe -NoProfile -ExecutionPolicy Bypass -File (Join-Path $root 'tests\net-req\req-build-dilc.ps1') -Quiet 2>&1)
        $ok = $LASTEXITCODE -eq 0
    }
    $ErrorActionPreference = 'Stop'
    $prep | ForEach-Object { "$_" } | Set-Content -Path $prepLog -Encoding UTF8
    if (-not $ok) {
        Write-Host 'dilc did not build; no suite was run. The end of the log:' -ForegroundColor Red
        $prep | Select-Object -Last 25 | ForEach-Object { Write-Host "    $_" }
        exit 1
    }
}

# ---------------------------------------------------------------------------
# Running them.
# ---------------------------------------------------------------------------
function Format-Arg([string] $s) {
    if ($s -match '[\s"&|<>^()%!]') { return '"' + ($s -replace '"', '\"') + '"' }
    return $s
}

function Start-Suite($job) {
    # cmd does the redirection, so the log is stdout and stderr in the order written.
    $inner = (Format-Arg $psExe) + ' -NoProfile -ExecutionPolicy Bypass -File ' +
             (($job.Argv | ForEach-Object { Format-Arg $_ }) -join ' ')
    $psi = New-Object System.Diagnostics.ProcessStartInfo
    $psi.FileName        = $env:ComSpec
    $psi.Arguments       = '/d /s /c "' + $inner + ' > ' + (Format-Arg $job.Log) + ' 2>&1"'
    $psi.UseShellExecute = $false
    $psi.CreateNoWindow  = $true
    $job | Add-Member -Force NoteProperty Process ([System.Diagnostics.Process]::Start($psi))
    $job | Add-Member -Force NoteProperty Watch ([System.Diagnostics.Stopwatch]::StartNew())
    $job | Add-Member -Force NoteProperty Reaped $false
}

# What a suite's output says: its result and its pass/fail counts.
function Read-Result($job, [object[]] $lines, [int] $code) {
    if ($job.Kind -eq 'cmake') {
        $m = $lines | Select-String '^dil-test-result: (.*);(\d+);(\d+)\s*$' | Select-Object -Last 1
        if ($m) { return @($m.Matches[0].Groups[1].Value, [int]$m.Matches[0].Groups[2].Value, [int]$m.Matches[0].Groups[3].Value) }
        return @("failed (exit $code)", 0, 1)
    }
    $t = $lines | Select-String 'Totals: (\d+) passed, (\d+) failed' | Select-Object -Last 1
    if ($t) { return @('ran', [int]$t.Matches[0].Groups[1].Value, [int]$t.Matches[0].Groups[2].Value) }
    if ($code -eq 0) { return @('ran (exit 0)', 0, 0) }
    return @("failed (exit $code)", 0, $(if ($code -gt 0) { $code } else { 1 }))
}

function Write-SuiteLine($row) {
    if ($row.Failed -gt 0)             { $tag = 'FAIL'; $color = 'Red' }
    elseif ($row.Result -like 'skip*') { $tag = 'SKIP'; $color = 'DarkGray' }
    else                               { $tag = 'pass'; $color = 'Green' }
    $what = if ($row.Result -ne 'ran') { $row.Result } elseif ($row.Failed) { "$($row.Failed) failed, $($row.Passed) passed" } else { "$($row.Passed) passed" }
    Write-Host ('{0} {1,7:N1}s  {2}  ({3})' -f $tag, $row.Seconds, $row.Suite, $what) -ForegroundColor $color
}

$cap = if ($Jobs -gt 0) { $Jobs } else { [int]::MaxValue }
Write-Host ("{0} suites, {1}; logs in {2}" -f $jobList.Count,
    $(if ($Jobs -gt 0) { "$Jobs at a time" } else { 'all at once' }), $logs)
Write-Host ''
$rows | ForEach-Object { Write-SuiteLine $_ }   # the skipped and missing ones, already known

$sweep   = [System.Diagnostics.Stopwatch]::StartNew()
$pending = New-Object System.Collections.Generic.List[object]
$jobList | ForEach-Object { $pending.Add($_) }
$running = New-Object System.Collections.Generic.List[object]
$jobRows = @{}
try {
    while ($pending.Count -or $running.Count) {
        # Start what the cap allows; one 'serial' suite at a time.
        $i = 0
        while ($i -lt $pending.Count -and $running.Count -lt $cap) {
            $job = $pending[$i]
            if ($job.Lane -and @($running | Where-Object { $_.Lane -eq $job.Lane }).Count) { $i++; continue }
            $pending.RemoveAt($i)
            Start-Suite $job
            $running.Add($job)
        }

        $done = @($running | Where-Object { $_.Process.HasExited })
        foreach ($job in $done) {
            $job.Process.WaitForExit()
            $job.Watch.Stop()
            $job.Reaped = $true
            $lines = if (Test-Path $job.Log) { @(Get-Content $job.Log) } else { @() }
            $r = Read-Result $job $lines $job.Process.ExitCode
            $row = Add-Row $job.Suite $r[0] $r[1] $r[2] $job.Watch.Elapsed.TotalSeconds $job.Log
            $jobRows[$job.Suite] = $row
            Write-SuiteLine $row
            if ($row.Failed -gt 0 -and -not $verboseRun) {
                Write-Host "       log: $($job.Log)" -ForegroundColor DarkGray
                $lines | Select-Object -Last 20 | ForEach-Object { Write-Host "       $_" -ForegroundColor DarkGray }
            }
        }
        if ($done.Count) {
            # By the flag, not List.Remove: PSObject equality is no help with [pscustomobject]s.
            $left = @($running | Where-Object { -not $_.Reaped })
            $running.Clear()
            $left | ForEach-Object { $running.Add($_) }
        } else {
            Start-Sleep -Milliseconds 200
        }
    }
} finally {
    # Ctrl+C, or this script failing: take the suites still running down with it.
    foreach ($job in $running) {
        if (-not $job.Process.HasExited) { & taskkill.exe /T /F /PID $job.Process.Id 2>&1 | Out-Null }
    }
}
$sweep.Stop()

# ---------------------------------------------------------------------------
# -Device: each CMake suite's own targets on the phone, one at a time.
# ---------------------------------------------------------------------------
if ($Device) {
    foreach ($job in ($jobList | Where-Object { $_.Kind -eq 'cmake' -and $jobRows[$_.Suite].Result -eq 'ran' })) {
        $names = [regex]::Matches((Get-Content -Raw (Join-Path $job.Dir 'CMakeLists.txt')), 'dil_add_test\(\s*(\S+)') |
            ForEach-Object { $_.Groups[1].Value }
        foreach ($n in $names) {
            Write-Host "--- $($job.Suite) :: $n (device) ---" -ForegroundColor DarkCyan
            & (Join-Path $root 'tests\dil-test-device.ps1') -Project $job.Dir -Target $n -Serial $Serial
            Add-Row "$($job.Suite) :: $n" 'device' 0 ([Math]::Max($LASTEXITCODE, 0)) | Out-Null
        }
    }
}

# ---------------------------------------------------------------------------
# -Verbose: every failed suite again, alone, with its whole output here.
# ---------------------------------------------------------------------------
if ($verboseRun) {
    foreach ($job in ($jobList | Where-Object { $jobRows[$_.Suite].Failed -gt 0 })) {
        $row = $jobRows[$job.Suite]
        Write-Host ''
        Write-Host "=== $($job.Suite) (again, alone) ===" -ForegroundColor Cyan
        $ErrorActionPreference = 'Continue'
        $out = @()
        & $psExe -NoProfile -ExecutionPolicy Bypass -File @($job.RerunArgv) 2>&1 |
            ForEach-Object { $line = "$_"; $out += $line; Write-Host $line }
        $code = $LASTEXITCODE
        $ErrorActionPreference = 'Stop'
        $r = Read-Result $job $out $code
        $row.Rerun = if ($r[2] -gt 0) { 'failed' } else { 'passed' }
        if ($row.Rerun -eq 'passed') {
            Write-Host "$($job.Suite) passed alone: it failed only beside the other suites" -ForegroundColor Yellow
        }
    }
}

# ---------------------------------------------------------------------------
# Totals; the whole table goes to build\dt-logs\summary.txt.
# ---------------------------------------------------------------------------
# Format-Table -AutoSize measures the host's window width, which a
# non-interactive/redirected run (this script is often piped to a log) has
# none of -- it then silently prints nothing at all. Out-String -Width forces
# a wide render regardless.
$columns = @('Suite', 'Result', 'Passed', 'Failed', 'Seconds') + @(if ($verboseRun) { 'Rerun' })
$summary = Join-Path $logs 'summary.txt'
($rows | Format-Table -Property ($columns + 'Log') -AutoSize | Out-String -Width 400) | Set-Content -Path $summary -Encoding UTF8

$bad     = @($rows | Where-Object { $_.Failed -gt 0 })
$skipped = @($rows | Where-Object { $_.Result -like 'skip*' }).Count
$checksP = ($rows | Measure-Object -Property Passed -Sum).Sum
$checksF = ($rows | Measure-Object -Property Failed -Sum).Sum
Write-Host ''
if ($bad.Count) {
    Write-Host 'failed:' -ForegroundColor Red
    ($bad | Format-Table -Property $columns -AutoSize | Out-String -Width 200) -split "`r?`n" |
        Where-Object { $_.Trim() } | ForEach-Object { Write-Host "  $_" }
}
Write-Host ("{0} suites: {1} passed, {2} failed, {3} skipped; checks {4} passed, {5} failed; {6:N0}s (table: {7})" -f
    $rows.Count, ($rows.Count - $bad.Count - $skipped), $bad.Count, $skipped, $checksP, $checksF,
    $sweep.Elapsed.TotalSeconds, $summary) -ForegroundColor $(if ($bad.Count) { 'Red' } else { 'Green' })
exit ([Math]::Min([int]$checksF, 127))

