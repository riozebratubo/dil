# Builds and runs view_dtest.cpp, the port of
# view-test.ps1 onto dil/test: dilc compiles view-test.dil, unchanged, and
# view_dtest.cpp drives the screen it makes frame by frame, with no window --
# now DIL_TEST cases with dil/test's own runner instead of one hand-rolled
# tally. view-test.ps1 stays as it was.
#
#   tests\runtime-anim-states\view-dtest.ps1 [-Quiet]
#
# Uses the dilc the last build made. Scratch output goes to build\view-dtest.
[CmdletBinding()]
param([switch]$Quiet)

$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$here = $PSScriptRoot
$work = Join-Path $root 'build\view-dtest'
$gen  = Join-Path $work 'gen'
New-Item -ItemType Directory -Force -Path $gen | Out-Null

$dilc = Join-Path $root 'build\dilc\bin\dilc.exe'
if (-not (Test-Path $dilc)) { throw "no dilc at $dilc; build first" }
$prev = $ErrorActionPreference
$ErrorActionPreference = 'Continue'
$log = (& $dilc (Join-Path $here 'view-test.dil') -o $gen 2>&1 | ForEach-Object { "$_" } | Out-String).Trim()
$code = $LASTEXITCODE
$ErrorActionPreference = $prev
if ($code -ne 0) { $log; throw 'dilc failed on view-test.dil' }
if ($log -and -not $Quiet) { $log }

$exe = Join-Path $work 'view_dtest.exe'

$runtime = @('dil', 'dil_after', 'dil_input', 'dil_tap', 'dil_drag', 'dil_pinch', 'dil_wheel', 'dil_mousearea',
             'dil_focus', 'dil_item', 'dil_row', 'dil_flow', 'dil_grid', 'dil_stack',
             'dil_anim', 'dil_easing', 'dil_animation', 'dil_anim_group', 'dil_anim_property',
             'dil_anim_action', 'dil_anim_spring', 'dil_anim_smoothed', 'dil_behavior', 'dil_anim_anchor', 'dil_anim_parent', 'dil_view_transition',
             'dil_textbuffer', 'dil_validator', 'dil_textinput', 'dil_input_mask', 'dil_file_dialog', 'dil_pick', 'dil_drop', 'dil_flick', 'dil_fling',
             'dil_scrollbar', 'dil_builtins', 'dil_log', 'dil_unicode', 'dil_regex', 'dil_i18n', 'dil_a11y', 'dil_screen', 'dil_settings', 'dil_window', 'dil_fontelems', 'dil_created', 'dil_signal', 'dil_view') |
    ForEach-Object { Join-Path $root "dil\runtime\$_.cpp" }
$render = Get-ChildItem (Join-Path $root 'dil\render') -Filter '*.cpp' | ForEach-Object { $_.FullName }
$support = @(Join-Path $root 'dil\support\dil_desktop.cpp')
# dil.cpp already supplies want_next_frame/want_frame_at/want_frame_in and
# run_frame_tasks, so dil_test_host.cpp is not linked here (it would collide).
$dtest = @('dil_test', 'dil_test_loop', 'dil_test_main') |
    ForEach-Object { Join-Path $root "dil\test\$_.cpp" }

$srcs = @((Join-Path $here 'view_dtest.cpp'), (Join-Path $gen 'view-test.dil.cpp')) + $runtime + $render + $support + $dtest

$cl = "cl /nologo /MP /std:c++17 /EHsc /W3 /O2 /D_CRT_SECURE_NO_WARNINGS /I$root /I$gen " +
      ($srcs -join ' ') + " /Fe$exe /Fo$work\ /link /INCREMENTAL:NO opengl32.lib user32.lib"

. (Join-Path $root 'tests\harness\dil-cl.ps1')   # Invoke-DilCl, Get-DilControls: the runtime's objects are shared
$out = Invoke-DilCl $cl -Work $work
if ($LASTEXITCODE -ne 0) {
    $out | Where-Object { "$_" -match 'error' } | ForEach-Object { "$_" }
    throw 'the test did not build'
}
$ours = $out | Where-Object { "$_" -match 'warning' -and "$_" -notmatch 'third_party' }
if ($ours) { $ours | ForEach-Object { "$_" } }
if (-not $Quiet) { "built $exe" }

& $exe 2>&1 | ForEach-Object { "$_" }
exit $LASTEXITCODE
