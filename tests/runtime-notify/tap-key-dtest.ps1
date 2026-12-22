<#
.SYNOPSIS
    Builds and runs tap_key_dtest.cpp: a Windows toast's tap URI must carry
    this install's key, or deliver_tap_uri() drops it (review 2026-11-04h). No
    DIL, no dilc, no window; registers under a test app id in HKCU and removes
    it again.

.EXAMPLE
    .\tests\runtime-notify\tap-key-dtest.ps1
#>
[CmdletBinding()]
param([switch] $Quiet, [string] $TestArgs = '')

$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$here = $PSScriptRoot
$work = Join-Path $root 'build\tap-key-dtest'
New-Item -ItemType Directory -Force -Path $work | Out-Null

$exe   = Join-Path $work 'tap-key-dtest.exe'
$dtest = @('dil_test', 'dil_test_main') | ForEach-Object { Join-Path $root "dil\test\$_.cpp" }
$srcs  = @(
    (Join-Path $here 'tap_key_dtest.cpp'),
    (Join-Path $root 'dil\notify\dil_notify_win32.cpp'),
    (Join-Path $root 'dil\runtime\dil_log.cpp')) + $dtest

$cl = "cl /nologo /MP /std:c++17 /EHsc /W3 /O2 /D_CRT_SECURE_NO_WARNINGS /I$root " +
      ($srcs -join ' ') + " /Fe$exe /Fo$work\ /link /INCREMENTAL:NO runtimeobject.lib advapi32.lib shell32.lib"

. (Join-Path $root 'tests\harness\dil-cl.ps1')   # Invoke-DilCl: the runtime's objects are shared
$out = Invoke-DilCl $cl -Work $work
if ($LASTEXITCODE -ne 0) {
    $out | ForEach-Object { "$_" }
    throw 'the test did not build'
}
$ours = $out | Where-Object { "$_" -match 'warning' -and "$_" -notmatch 'third_party' }
if ($ours -and -not $Quiet) { $ours | ForEach-Object { "$_" } }
if (-not $Quiet) { "built $exe" }

& $exe $TestArgs.Split(' ', [System.StringSplitOptions]::RemoveEmptyEntries) 2>&1 |
    ForEach-Object { "$_" }
exit $LASTEXITCODE
