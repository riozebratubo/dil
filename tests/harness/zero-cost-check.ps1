<#
.SYNOPSIS
    proves no DIL Test code reaches an app.

.DESCRIPTION
    Lists the defined symbols of each app's unstripped libmain.so (llvm-nm) and
    fails if any belongs to DIL Test (dil::test, dil_test_*). As the control,
    the same pattern is run over the self-test build's dil_test.lib, where it
    must find plenty -- or the check is looking in the wrong place.

    Also prints what dil::log (dil_log.cpp, which every app now links) costs
    each app, from llvm-nm's symbol sizes.

    Builds nothing: build the apps first (an app's files)
    and the self-test (tests\harness\selftest.ps1).

.EXAMPLE
    .\tests\harness\zero-cost-check.ps1
#>
[CmdletBinding()]
param(
    [string[]] $Apps = @('notes', 'blank', 'btprobe', 'docpage', 'fetch', 'sql', 'icons')
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)

$sdk = $env:ANDROID_SDK_ROOT
if (-not $sdk) { $sdk = $env:ANDROID_HOME }
if (-not $sdk) { $sdk = Join-Path $env:LOCALAPPDATA 'Android\Sdk' }
$ndk = Get-ChildItem (Join-Path $sdk 'ndk') -Directory |
    Sort-Object { [version]$_.Name } | Select-Object -Last 1 -ExpandProperty FullName
$nm = Join-Path $ndk 'toolchains\llvm\prebuilt\windows-x86_64\bin\llvm-nm.exe'

$pattern = 'dil::test|dil_test_|DilTest'
$failed = $false

$control = Join-Path $root 'build\dil-test-selftest\Release\dil_test.lib'
if (-not (Test-Path $control)) { throw "no control: build the self-test first ($control)" }
$c = @(& $nm --defined-only --demangle $control 2>$null | Where-Object { $_ -match $pattern })
"control  dil_test.lib: $($c.Count) DIL Test symbols (must be > 0)"
if ($c.Count -eq 0) { $failed = $true }

foreach ($a in $Apps) {
    $so = Join-Path $root "build\arm64-v8a-$a\libmain.so"
    if (-not (Test-Path $so)) { "{0,-18} not built ({1})" -f $a, $so; $failed = $true; continue }
    $syms = & $nm --defined-only --demangle --print-size $so
    $hits = @($syms | Where-Object { $_ -match $pattern })
    $logBytes = 0
    foreach ($l in $syms) {
        if ($l -match '^[0-9a-f]+ ([0-9a-f]+) \w (dil::log.*|dil::set_log_hook.*|dil::\(anonymous namespace\)::(write|vlog).*)$') {
            $logBytes += [Convert]::ToInt64($Matches[1], 16)
        }
    }
    $size = (Get-Item $so).Length
    "{0,-18} {1,3} DIL Test symbols   dil::log {2,5} B of code   libmain.so {3:N0} B" -f $a, $hits.Count, $logBytes, $size
    if ($hits.Count -gt 0) {
        $hits | Select-Object -First 10 | ForEach-Object { "    $_" }
        $failed = $true
    }
}
if ($failed) { 'FAILED'; exit 1 }
'ok: no DIL Test code in any app'
