<#
.SYNOPSIS
    Builds and runs heif_limits_test.cpp: the HEIF container parser
    (dil/runtime/dil_heif.cpp) on files written to make it hold or work too
    much, and the sample-to-chunk mapping of a track. Needs no Python.

.EXAMPLE
    .\tests\media-image-formats\heif-limits-test.ps1
#>
[CmdletBinding()]
param([switch] $Quiet)

$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$here = $PSScriptRoot
$work = Join-Path $root 'build\heif-limits-test'
New-Item -ItemType Directory -Force -Path $work | Out-Null

$exe  = Join-Path $work 'heif-limits-test.exe'
$srcs = @((Join-Path $here 'heif_limits_test.cpp'), (Join-Path $root 'dil\runtime\dil_heif.cpp'))
$cl   = "cl /nologo /std:c++17 /EHsc /W4 /O2 /D_CRT_SECURE_NO_WARNINGS /I$root " +
        ($srcs -join ' ') + " /Fe$exe /Fo$work\ /link /INCREMENTAL:NO"

. (Join-Path $root 'tests\harness\dil-cl.ps1')   # Invoke-DilCl, Get-DilControls: the runtime's objects are shared
$out = Invoke-DilCl $cl -Work $work
if ($LASTEXITCODE -ne 0) {
    $out | Where-Object { "$_" -match 'error|LNK' } | ForEach-Object { "$_" }
    throw 'the test did not build'
}
$ours = $out | Where-Object { "$_" -match 'warning' }
if ($ours -and -not $Quiet) { $ours | ForEach-Object { "$_" } }
if (-not $Quiet) { "built $exe" }

& $exe 2>&1 | ForEach-Object { "$_" }
exit $LASTEXITCODE
