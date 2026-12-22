# Builds and runs under_color_dtest.cpp: dil::solid_color_at(), the colour a
# frame paints at a point, which the Android host reads the status bar's icon
# colour from in an edge-to-edge window (dil_app_android.cpp).
#
#   tests\runtime-visuals\under-color-dtest.ps1 [-Quiet]
#
# Compiled with MSVC against dil/render only: the draw list and the font atlas
# the draw list names. Nothing is drawn and no GL context is ever made.
# Scratch output goes to build\under-color-dtest.
[CmdletBinding()]
param([switch]$Quiet)

$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$here = $PSScriptRoot
$work = Join-Path $root 'build\under-color-dtest'
New-Item -ItemType Directory -Force -Path $work | Out-Null

$exe = Join-Path $work 'under_color_dtest.exe'

$render = Get-ChildItem (Join-Path $root 'dil\render') -Filter '*.cpp' |
    ForEach-Object { $_.FullName }

# /W3: dil/test's own sources are only ever built at /W3 (dil_test.cmake's own
# choice), and this script compiles them in the same command line.
$dtest = @('dil_test', 'dil_test_loop', 'dil_test_main', 'dil_test_host') |
    ForEach-Object { Join-Path $root "dil\test\$_.cpp" }

$srcs = @((Join-Path $here 'under_color_dtest.cpp'), (Join-Path $root 'dil\runtime\dil_log.cpp'),
          (Join-Path $root 'dil\runtime\dil_after.cpp')) + $render + $dtest

$cl = "cl /nologo /MP /std:c++17 /EHsc /W3 /O2 /D_CRT_SECURE_NO_WARNINGS /I$root " +
      ($srcs -join ' ') + " /Fe$exe /Fo$work\ /link /INCREMENTAL:NO opengl32.lib"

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
