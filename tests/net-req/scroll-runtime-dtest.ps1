<#
.SYNOPSIS
    builds and runs scroll_runtime_dtest.cpp, which ports
    scroll-runtime-test.cpp's checks onto dil/test. No .dil, no dilc.
    scroll-runtime-test.cpp stays as it is (run through
    tests\net-req\runtime-test.ps1 -Name scroll-runtime-test).

.EXAMPLE
    .\tests\net-req\scroll-runtime-dtest.ps1
    .\tests\net-req\scroll-runtime-dtest.ps1 -TestArgs '-repeat 3 -shuffle'
#>
[CmdletBinding()]
param([switch] $Quiet, [string] $TestArgs = '')

$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$here = $PSScriptRoot
$work = Join-Path $root 'build\scroll-runtime-dtest'
New-Item -ItemType Directory -Force -Path $work | Out-Null

$exe = Join-Path $work 'scroll-runtime-dtest.exe'

$runtime = @('dil', 'dil_input', 'dil_tap', 'dil_drag', 'dil_pinch', 'dil_wheel', 'dil_mousearea',
             'dil_focus', 'dil_item', 'dil_row', 'dil_flow', 'dil_grid', 'dil_stack',
             'dil_anim', 'dil_easing', 'dil_animation', 'dil_anim_group', 'dil_anim_property',
             'dil_anim_action', 'dil_anim_spring', 'dil_anim_smoothed', 'dil_behavior',
             'dil_anim_anchor', 'dil_anim_parent', 'dil_view_transition',
             'dil_textbuffer', 'dil_validator', 'dil_textinput', 'dil_input_mask', 'dil_file_dialog', 'dil_pick', 'dil_drop', 'dil_flick', 'dil_fling',
             'dil_scrollbar', 'dil_builtins', 'dil_log', 'dil_unicode', 'dil_regex', 'dil_i18n', 'dil_a11y', 'dil_screen', 'dil_settings', 'dil_window', 'dil_fontelems', 'dil_timer', 'dil_model',
             'dil_loader', 'dil_created', 'dil_signal', 'dil_view', 'dil_shape', 'dil_shape_ext', 'dil_shader_effect', 'dil_effects', 'dil_perspective', 'dil_pathview', 'dil_table', 'dil_tree') |
    ForEach-Object { Join-Path $root "dil\runtime\$_.cpp" }
$render  = Get-ChildItem (Join-Path $root 'dil\render') -Filter '*.cpp' | ForEach-Object { $_.FullName }
$support = @(Join-Path $root 'dil\support\dil_desktop.cpp')
$dtest = @('dil_test', 'dil_test_main') | ForEach-Object { Join-Path $root "dil\test\$_.cpp" }

$srcs = @((Join-Path $here 'scroll_runtime_dtest.cpp')) + $runtime + $render + $support + $dtest

$cl = "cl /nologo /MP /std:c++17 /EHsc /W3 /O2 /D_CRT_SECURE_NO_WARNINGS /I$root " +
      ($srcs -join ' ') + " /Fe$exe /Fo$work\ /link /INCREMENTAL:NO opengl32.lib user32.lib"

. (Join-Path $root 'tests\harness\dil-cl.ps1')   # Invoke-DilCl, Get-DilControls: the runtime's objects are shared
$out = Invoke-DilCl $cl -Work $work
if ($LASTEXITCODE -ne 0) {
    $out | ForEach-Object { "$_" }
    throw 'the test did not build'
}
$ours = $out | Where-Object { "$_" -match 'warning' -and "$_" -notmatch 'third_party' -and "$_" -notmatch 'hides class member' }
if ($ours -and -not $Quiet) { $ours | ForEach-Object { "$_" } }
if (-not $Quiet) { "built $exe" }

& $exe $TestArgs.Split(' ', [System.StringSplitOptions]::RemoveEmptyEntries) 2>&1 | ForEach-Object { "$_" }
exit $LASTEXITCODE
