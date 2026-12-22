# Builds and runs anim_dtest.cpp, the port of
# anim-test.ps1 onto dil/test: same curve and behaviour checks, now
# DIL_TEST/DIL_TEST_ROWS cases with dil/test's own runner instead of one
# hand-rolled tally. anim-test.ps1 stays as it was.
#
#   tests\runtime-anim\anim-dtest.ps1 [-Quiet]
#
# Scratch output goes to build\anim-dtest.
[CmdletBinding()]
param([switch]$Quiet)

$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$here = $PSScriptRoot
$work = Join-Path $root 'build\anim-dtest'
New-Item -ItemType Directory -Force -Path $work | Out-Null

$exe  = Join-Path $work 'anim_dtest.exe'
$srcs = @(
    (Join-Path $here 'anim_dtest.cpp'),
    (Join-Path $root 'dil\runtime\dil_anim.cpp'),
    (Join-Path $root 'dil\runtime\dil_easing.cpp'),
    (Join-Path $root 'dil\runtime\dil_log.cpp'),
    (Join-Path $root 'dil\runtime\dil_after.cpp'),
    (Join-Path $root 'dil\test\dil_test.cpp'),
    (Join-Path $root 'dil\test\dil_test_loop.cpp'),
    (Join-Path $root 'dil\test\dil_test_main.cpp'),
    (Join-Path $root 'dil\test\dil_test_host.cpp'))
# dil_anim.h brings the animation elements in with it; the test links none of
# them. dil_test_host.cpp supplies the want_next_frame/want_frame_at/
# want_frame_in no-ops dil_anim.cpp asks for; anim-test.cpp used to define
# these itself, which anim_dtest.cpp no longer needs to.

# /W3: dil/test's own sources (dil_test.cpp and friends) are only ever built
# at /W3 (dil_test.cmake's own choice), and this script compiles them in the
# same command line as anim_dtest.cpp.
$cl = "cl /nologo /MP /std:c++17 /EHsc /W3 /O2 /D_CRT_SECURE_NO_WARNINGS /I$root " +
      ($srcs -join ' ') + " /Fe$exe /Fo$work\ /link /INCREMENTAL:NO"

. (Join-Path $root 'tests\harness\dil-cl.ps1')   # Invoke-DilCl, Get-DilControls: the runtime's objects are shared
$out = Invoke-DilCl $cl -Work $work
if ($LASTEXITCODE -ne 0) {
    $out | ForEach-Object { "$_" }
    throw 'the test did not build'
}
if (-not $Quiet) { $out | ForEach-Object { "$_" } }

& $exe 2>&1 | ForEach-Object { "$_" }
exit $LASTEXITCODE
