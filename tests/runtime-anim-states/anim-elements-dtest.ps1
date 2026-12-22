# Builds and runs anim_elements_dtest.cpp, the port of
# anim-elements-test.ps1 onto dil/test: same easing curves and animation
# elements, now DIL_TEST cases with dil/test's own runner instead of one
# hand-rolled tally. anim-elements-test.ps1 stays as it was.
#
#   tests\runtime-anim-states\anim-elements-dtest.ps1 [-Quiet]
#
# Scratch output goes to build\anim-elements-dtest.
#
# The suite defines its own want_next_frame/want_frame_at/want_frame_in (its
# last test reads what they were asked), so this links neither dil.cpp nor
# dil_test_host.cpp -- either would collide with them -- and, since nothing
# here uses TRY_VERIFY/TRY_COMPARE, neither dil_test_loop.cpp nor
# dil_after.cpp: just dil_test.cpp and dil_test_main.cpp, the runner's two
# always-needed sources.
[CmdletBinding()]
param([switch]$Quiet)

$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$here = $PSScriptRoot
$work = Join-Path $root 'build\anim-elements-dtest'
New-Item -ItemType Directory -Force -Path $work | Out-Null

$exe  = Join-Path $work 'anim_elements_dtest.exe'
$srcs = @(Join-Path $here 'anim_elements_dtest.cpp') +
        (@('dil_easing', 'dil_animation', 'dil_anim_group', 'dil_anim_property', 'dil_anim_action',
           'dil_anim_spring', 'dil_anim_smoothed', 'dil_behavior', 'dil_anim') |
         ForEach-Object { Join-Path $root "dil\runtime\$_.cpp" }) +
        (@('dil_test', 'dil_test_main') | ForEach-Object { Join-Path $root "dil\test\$_.cpp" }) +
        (Join-Path $root 'dil\runtime\dil_log.cpp')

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
