<#
.SYNOPSIS
    builds and runs json_unit_dtest.cpp, which ports
    json_unit_test.cpp's checks onto dil/test. No DIL, no dilc, no window, no
    dil::net. json_unit_test.cpp/json-unit-test.ps1 stay as they are.

.EXAMPLE
    .\tests\net-core\json-unit-dtest.ps1
    .\tests\net-core\json-unit-dtest.ps1 -TestArgs '-repeat 3 -shuffle'
#>
[CmdletBinding()]
param([switch] $Quiet, [string] $TestArgs = '')

$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$here = $PSScriptRoot
$work = Join-Path $root 'build\json-unit-dtest'
New-Item -ItemType Directory -Force -Path $work | Out-Null

$exe = Join-Path $work 'json-unit-dtest.exe'

# /W3, not json-unit-test.ps1's /W4: dil/test's own sources are only ever
# built at /W3 (dil_test.cmake's own choice), and this script compiles them in
# the same command line as json_unit_dtest.cpp.
$dtest = @('dil_test', 'dil_test_main') | ForEach-Object { Join-Path $root "dil\test\$_.cpp" }

$srcs = @(
    (Join-Path $here 'json_unit_dtest.cpp'),
    (Join-Path $root 'dil\json\dil_json.cpp'),
    (Join-Path $root 'dil\json\dil_json_net.cpp'),
    (Join-Path $root 'dil\runtime\dil_log.cpp')) + $dtest

$cl = "cl /nologo /MP /std:c++17 /EHsc /W3 /O2 /utf-8 /D_CRT_SECURE_NO_WARNINGS /I$root " +
      ($srcs -join ' ') + " /Fe$exe /Fo$work\ /link /INCREMENTAL:NO"

. (Join-Path $root 'tests\harness\dil-cl.ps1')   # Invoke-DilCl, Get-DilControls: the runtime's objects are shared
$out = Invoke-DilCl $cl -Work $work
if ($LASTEXITCODE -ne 0) {
    $out | ForEach-Object { "$_" }
    throw 'the test did not build'
}
$ours = $out | Where-Object { "$_" -match 'warning' -and "$_" -notmatch 'third_party' }
if ($ours -and -not $Quiet) { $ours | ForEach-Object { "$_" } }
if (-not $Quiet) { "built $exe" }

& $exe $TestArgs.Split(' ', [System.StringSplitOptions]::RemoveEmptyEntries) 2>&1 | ForEach-Object { "$_" }
exit $LASTEXITCODE
