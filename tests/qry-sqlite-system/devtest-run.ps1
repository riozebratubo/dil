<#
.SYNOPSIS
    Builds, installs and runs tests\qry-sqlite-system\devtest's
    variants on a phone, and reads their results out of logcat.

.DESCRIPTION
    Each variant is its own package (com.example.dil.sqlsys.<variant>), so
    nothing else on the phone is touched. A variant's suite starts with the
    app; this waits for its "DIL_TEST_EXIT <n>" line (tag DilTest), prints the
    failures and the totals (all of it with -Full), keeps the whole log in
    build\sqlsys-devtest-<variant>.log, and stops the app.

.EXAMPLE
    .\tests\qry-sqlite-system\devtest-run.ps1
    .\tests\qry-sqlite-system\devtest-run.ps1 -Variant conformance -NoBuild -Full
#>
[CmdletBinding()]
param(
    [string[]] $Variant = @('conformance', 'bundled', 'gen', 'map'),
    [string]   $Serial = $env:ANDROID_SERIAL,
    [int]      $TimeoutSeconds = 180,
    [switch]   $NoBuild,
    [switch]   $Full
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$adb  = Join-Path $env:LOCALAPPDATA 'Android\Sdk\platform-tools\adb.exe'
# `pwsh -File ... -Variant a,b` hands the list over as one string.
$Variant = @($Variant | ForEach-Object { $_ -split ',' } | Where-Object { $_ })

# The screen may be dozing; a NativeActivity started then may never get a window.
$wake = & $adb -s $Serial shell dumpsys power | Select-String 'mWakefulness='
if ("$wake" -notmatch 'Awake') { & $adb -s $Serial shell input keyevent KEYCODE_WAKEUP | Out-Null }

$failed = 0
foreach ($v in $Variant) {
    if (-not $NoBuild) {
        $b = & pwsh -NoProfile -File (Join-Path $root 'build.ps1') -Project tests\qry-sqlite-system\devtest -Variant $v -MinSdk 28 2>&1
        if ($LASTEXITCODE -ne 0) { $b | Select-Object -Last 30 | ForEach-Object { "$_" }; "FAIL ${v}: did not build"; $failed++; continue }
    }
    $apk = Join-Path $root "out\devtest-$v.apk"
    $pkg = "com.example.dil.sqlsys.$v"
    $i = & $adb -s $Serial install -r $apk 2>&1
    if ($LASTEXITCODE -ne 0) { "$i"; "FAIL ${v}: did not install"; $failed++; continue }
    & $adb -s $Serial shell am force-stop $pkg | Out-Null
    & $adb -s $Serial logcat -c | Out-Null
    & $adb -s $Serial shell am start -n "$pkg/android.app.NativeActivity" | Out-Null

    $log  = Join-Path $root "build\sqlsys-devtest-$v.log"
    $done = $null
    $t0   = Get-Date
    while (-not $done -and ((Get-Date) - $t0).TotalSeconds -lt $TimeoutSeconds) {
        Start-Sleep -Milliseconds 1500
        $lines = & $adb -s $Serial logcat -d -s 'DilTest:*' 'DIL:*' 'AndroidRuntime:E' 'DEBUG:*' 2>$null
        $done = $lines | Select-String 'DIL_TEST_EXIT (\d+)' | Select-Object -Last 1
    }
    $lines | Set-Content -Path $log -Encoding UTF8
    & $adb -s $Serial shell am force-stop $pkg | Out-Null
    "== $v ($pkg)"
    if ($Full) { $lines } else { $lines | Where-Object { $_ -match 'FAIL|Totals|Loc:|Actual|Expected|DIL_TEST_EXIT|FATAL|signal|BENCH' } }
    if (-not $done) { "FAIL ${v}: no DIL_TEST_EXIT within $TimeoutSeconds s (log: $log)"; $failed++; continue }
    if ([int]$done.Matches[0].Groups[1].Value -ne 0) { $failed++ }
}
exit $failed
