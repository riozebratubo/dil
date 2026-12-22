<#
.SYNOPSIS
    Builds and runs json_stream_dtest.cpp -- dil::json's
    streaming Parser, Reader and ElementStream -- on dil/test.

.DESCRIPTION
    dil_json.cpp and dil_json_stream.cpp, and nothing of dil::net. The suite's
    main check splits every document of a corpus at every byte and insists the
    push parser agrees with json::parse(): the same value, or the same error at
    the same line, column and offset.

.EXAMPLE
    .\tests\net-http\json-stream-test.ps1
#>
[CmdletBinding()]
param([switch] $Quiet, [string] $TestArgs = '')

$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$here = $PSScriptRoot
$work = Join-Path $root 'build\net2-json-stream'
New-Item -ItemType Directory -Force -Path $work | Out-Null

$exe   = Join-Path $work 'json-stream-test.exe'
$dtest = @('dil_test', 'dil_test_main') | ForEach-Object { Join-Path $root "dil\test\$_.cpp" }
$srcs  = @(
    (Join-Path $here 'json_stream_dtest.cpp'),
    (Join-Path $root 'dil\json\dil_json.cpp'),
    (Join-Path $root 'dil\json\dil_json_stream.cpp'),
    (Join-Path $root 'dil\runtime\dil_log.cpp')) + $dtest

$cl = "cl /nologo /MP /std:c++17 /EHsc /W4 /O2 /utf-8 /D_CRT_SECURE_NO_WARNINGS /I$root " +
      ($srcs -join ' ') + " /Fe$exe /Fo$work\ /link /INCREMENTAL:NO"

. (Join-Path $root 'tests\harness\dil-cl.ps1')   # Invoke-DilCl, Get-DilControls: the runtime's objects are shared
$out = Invoke-DilCl $cl -Work $work
if ($LASTEXITCODE -ne 0) {
    $out | ForEach-Object { "$_" }
    throw 'the test did not build'
}
$ours = $out | Where-Object { "$_" -match 'warning' -and "$_" -notmatch 'dil\\test\\' }
if ($ours -and -not $Quiet) { $ours | ForEach-Object { "$_" } }
if (-not $Quiet) { "built $exe" }

& $exe $TestArgs.Split(' ', [System.StringSplitOptions]::RemoveEmptyEntries) 2>&1 | ForEach-Object { "$_" }
exit $LASTEXITCODE
