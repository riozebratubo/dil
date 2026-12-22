# Builds and runs path_dtest.cpp, the port of path-test.ps1
# onto dil/test: same cases (flattening, the SVG subset, filling, stroking),
# now DIL_TEST/DIL_TEST_ROWS cases with dil/test's own runner instead of one
# hand-rolled tally. path-test.ps1 stays as it was.
#
#   tests\runtime-visuals\path-dtest.ps1 [-Quiet]
#
# Compiled with MSVC against dil/render only: the path module, the draw list
# and the font atlas the draw list names. Nothing is drawn and no GL context
# is ever made. Scratch output goes to build\path-dtest.
[CmdletBinding()]
param([switch]$Quiet)

$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$here = $PSScriptRoot
$work = Join-Path $root 'build\path-dtest'
New-Item -ItemType Directory -Force -Path $work | Out-Null

$exe = Join-Path $work 'path_dtest.exe'

$render = Get-ChildItem (Join-Path $root 'dil\render') -Filter '*.cpp' |
    ForEach-Object { $_.FullName }

# /W3, not path-test.ps1's /W4: dil/test's own sources are only ever built at
# /W3 (dil_test.cmake's own choice), and this script compiles them in the same
# command line as path_dtest.cpp.
$dtest = @('dil_test', 'dil_test_loop', 'dil_test_main', 'dil_test_host') |
    ForEach-Object { Join-Path $root "dil\test\$_.cpp" }

$srcs = @((Join-Path $here 'path_dtest.cpp'), (Join-Path $root 'dil\runtime\dil_log.cpp'),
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
