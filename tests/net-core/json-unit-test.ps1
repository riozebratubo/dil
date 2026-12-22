<#
.SYNOPSIS
    Builds and runs the dil::json unit test on this machine.

.DESCRIPTION
    The test, dil_json.cpp and dil_json_net.cpp -- and nothing else. Not one
    object file of dil::net is linked, which is the point as much as the
    checks are: Response::json() lives in its own translation unit, so an app
    that fetches without parsing links no parser and this test links no
    network.

    It covers the value and its typed accessors, reads that cannot fail
    (a missing key, a wrong type, a chain through nothing), numbers (int64 kept
    apart from double, the shortest round trip, and everything RFC 8259 does
    not allow), strings (every escape, surrogate pairs, UTF-8 validated in and
    passed through out), strictness and where a parse stopped (line, column,
    offset, depth limit), the two opt-in relaxations (comments and trailing
    commas), building a document, printing it compact and pretty, a round-trip
    suite that insists text -> value -> text -> value -> text lands on the same
    string, and Response::json().

.EXAMPLE
    .\tests\net-core\json-unit-test.ps1
#>
[CmdletBinding()]
param([switch] $Quiet)

$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$here = $PSScriptRoot
$work = Join-Path $root 'build\json-unit-test'
New-Item -ItemType Directory -Force -Path $work | Out-Null

$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs      = & $vswhere -latest -products * -property installationPath
$vcvars  = Join-Path $vs 'VC\Auxiliary\Build\vcvars64.bat'

$exe  = Join-Path $work 'json-unit-test.exe'
$srcs = @(
    (Join-Path $here 'json_unit_test.cpp'),
    (Join-Path $root 'dil\json\dil_json.cpp'),
    (Join-Path $root 'dil\json\dil_json_net.cpp'))

$cl = "cl /nologo /std:c++17 /EHsc /W4 /O2 /utf-8 /D_CRT_SECURE_NO_WARNINGS /I$root " +
      ($srcs -join ' ') + " /Fe$exe /Fo$work\ /link /INCREMENTAL:NO"

$bat = Join-Path $work 'build.bat'
Set-Content -Path $bat -Encoding ASCII -Value @('@echo off', "call `"$vcvars`" >nul 2>&1", $cl)
$out = & cmd /c $bat 2>&1
if ($LASTEXITCODE -ne 0) {
    $out | Where-Object { "$_" -match 'error' } | ForEach-Object { "$_" }
    throw 'the test did not build'
}
$warnings = $out | Where-Object { "$_" -match 'warning' }
if ($warnings) { $warnings | ForEach-Object { "$_" } }
if (-not $Quiet) { "built $exe" }

& $exe 2>&1 | ForEach-Object { "$_" }
exit $LASTEXITCODE
