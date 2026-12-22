# Builds and runs drawlist_dtest.cpp: the draw list's commands and passes, and
# the gradient ramp atlas, as every backend is handed them.
#
#   tests\runtime-visuals\drawlist-dtest.ps1 [-Quiet]
#
# Compiled with MSVC against dil_draw.cpp, dil_gradient.cpp and dil_box_shadow.cpp, the GPU stubbed
# in the test itself: nothing is drawn and no context is made. Scratch output
# goes to build\drawlist-dtest.
[CmdletBinding()]
param([switch]$Quiet)

$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$here = $PSScriptRoot
$work = Join-Path $root 'build\drawlist-dtest'
New-Item -ItemType Directory -Force -Path $work | Out-Null

$exe = Join-Path $work 'drawlist_dtest.exe'

$dtest = @('dil_test', 'dil_test_loop', 'dil_test_main', 'dil_test_host') |
    ForEach-Object { Join-Path $root "dil\test\$_.cpp" }

$srcs = @((Join-Path $here 'drawlist_dtest.cpp'), (Join-Path $root 'dil\render\dil_draw.cpp'),
          (Join-Path $root 'dil\render\dil_gradient.cpp'), (Join-Path $root 'dil\render\dil_box_shadow.cpp'),
          (Join-Path $root 'dil\runtime\dil_log.cpp'),
          (Join-Path $root 'dil\runtime\dil_after.cpp')) + $dtest

$cl = "cl /nologo /MP /std:c++17 /EHsc /W3 /O2 /D_CRT_SECURE_NO_WARNINGS /I$root " +
      ($srcs -join ' ') + " /Fe$exe /Fo$work\ /link /INCREMENTAL:NO"

. (Join-Path $root 'tests\harness\dil-cl.ps1')   # Invoke-DilCl, Get-DilControls: the runtime's objects are shared
$out = Invoke-DilCl $cl -Work $work
if ($LASTEXITCODE -ne 0) {
    $out | ForEach-Object { "$_" }
    throw 'the test did not build'
}
$ours = $out | Where-Object { "$_" -match 'warning' -and "$_" -notmatch 'third_party' }
if ($ours) { $ours | ForEach-Object { "$_" } }
if (-not $Quiet) { "built $exe" }

& $exe 2>&1 | ForEach-Object { "$_" }
exit $LASTEXITCODE
