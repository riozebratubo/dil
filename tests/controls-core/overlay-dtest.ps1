<#
.SYNOPSIS
    builds and runs overlay_dtest.cpp, which drives
    overlay-test.dil through dil/test's DIL_TEST/EXPECT2, keeping the
    original's own raw frame()/tap() (not Screen<T>: several scenarios call a
    function on a nested element, which Screen<T>::call() cannot reach).
    Runs under either style.

.EXAMPLE
    .\tests\controls-core\overlay-dtest.ps1
    .\tests\controls-core\overlay-dtest.ps1 -TestArgs '-repeat 3 -shuffle'
#>
[CmdletBinding()]
param([switch] $Quiet, [string] $Style = 'material', [string] $TestArgs = '')

$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$here = $PSScriptRoot
$work = Join-Path $root "build\overlay-dtest-$Style"
$gen  = Join-Path $work 'gen'
New-Item -ItemType Directory -Force -Path $gen | Out-Null

$dilc = if ($env:DILC) { $env:DILC } else { Join-Path $root 'build\dilc\bin\dilc.exe' }
if (-not (Test-Path $dilc)) { throw "no dilc at $dilc; build first" }
$controls = Join-Path $root 'dil\controls'

. (Join-Path $root 'tests\harness\dil-cl.ps1')   # Invoke-DilCl, Get-DilControls: the runtime's objects are shared
# The controls are generated once per style into build\dt-objs, for every suite.
$ctlGen = Get-DilControls -Dilc $dilc -Style $Style
Clear-DilControlsCopy -Gen $gen -Controls $ctlGen
$gens = @(Get-ChildItem $ctlGen -Filter '*.dil.cpp' | ForEach-Object { $_.FullName })

& $dilc (Join-Path $here 'overlay-test.dil') -o $gen --controls $controls --style $Style
if ($LASTEXITCODE -ne 0) { throw 'dilc failed on overlay-test.dil' }
$own = @(Join-Path $gen 'overlay-test.dil.cpp')
$gens = @($gens | Where-Object { $own -notcontains $_ })

$exe = Join-Path $work 'overlay-dtest.exe'

$runtime = @('dil', 'dil_input', 'dil_tap', 'dil_drag', 'dil_pinch', 'dil_wheel', 'dil_mousearea',
             'dil_focus', 'dil_item', 'dil_row', 'dil_flow', 'dil_grid', 'dil_stack',
             'dil_anim', 'dil_easing', 'dil_animation', 'dil_anim_group', 'dil_anim_property',
             'dil_anim_action', 'dil_anim_spring', 'dil_anim_smoothed', 'dil_behavior',
             'dil_anim_anchor', 'dil_anim_parent', 'dil_view_transition',
             'dil_textbuffer', 'dil_validator', 'dil_textinput', 'dil_input_mask', 'dil_file_dialog', 'dil_pick', 'dil_drop', 'dil_flick', 'dil_fling',
             'dil_scrollbar', 'dil_builtins', 'dil_log', 'dil_unicode', 'dil_regex', 'dil_i18n', 'dil_date', 'dil_a11y', 'dil_screen', 'dil_settings', 'dil_window', 'dil_fontelems', 'dil_timer', 'dil_model',
             'dil_loader', 'dil_created', 'dil_signal', 'dil_view', 'dil_shape', 'dil_shape_ext', 'dil_shader_effect', 'dil_effects', 'dil_perspective', 'dil_vicon', 'dil_pathview', 'dil_table', 'dil_tree', 'dil_checkgroup', 'dil_popup', 'dil_tip', 'dil_swipe', 'dil_nav',
             'dil_image', 'dil_png', 'dil_inflate', 'dil_jpeg', 'dil_gif', 'dil_reflect', 'dil_after') |
    ForEach-Object { Join-Path $root "dil\runtime\$_.cpp" }
if ($Style -eq 'material2') {
    $runtime += @('dil_glow', 'dil_material') | ForEach-Object { Join-Path $root "dil\runtime\$_.cpp" }
} elseif ($Style -in 'fluent', 'cupertino', 'materialyou') {
    # Their PopupBackground throws its shadow with a RectangularGlow.
    $runtime += Join-Path $root 'dil\runtime\dil_glow.cpp'
}
$render  = Get-ChildItem (Join-Path $root 'dil\render') -Filter '*.cpp' | ForEach-Object { $_.FullName }
# The dynamic-colour engine and the material-color-utilities it sits on: the
# materialyou theme links them.
if ($Style -eq 'materialyou') {
    $render += Get-ChildItem (Join-Path $root 'dil\color') -Filter '*.cpp' | ForEach-Object { $_.FullName }
    $render += Get-ChildItem (Join-Path $root 'dil\third_party\mcu') -Recurse -Filter '*.cc' | ForEach-Object { $_.FullName }
}
$support = @(Join-Path $root 'dil\support\dil_desktop.cpp')
$dtest   = @('dil_test', 'dil_test_loop', 'dil_test_main', 'dil_test_screen', 'dil_test_find') |
    ForEach-Object { Join-Path $root "dil\test\$_.cpp" }

$srcs = @((Join-Path $here 'overlay_dtest.cpp')) + $own + $gens + $runtime + $render + $support + $dtest
$def  = '/DDIL_TEST_HOOKS /DDIL_STYLE_' + $Style.ToUpper()

$cl = "cl /nologo /MP /std:c++17 /EHsc /W4 /O2 /D_CRT_SECURE_NO_WARNINGS $def /I$root /I$gen /I$ctlGen " +
      ($srcs -join ' ') + " /Fe$exe /Fo$work\ /link /INCREMENTAL:NO opengl32.lib user32.lib"

$out = Invoke-DilCl $cl -Work $work
if ($LASTEXITCODE -ne 0) {
    $out | Where-Object { "$_" -match 'error' } | ForEach-Object { "$_" }
    throw 'the test did not build'
}
$ours = $out | Where-Object { "$_" -match 'warning' -and "$_" -notmatch 'third_party' }
if ($ours -and -not $Quiet) { $ours | ForEach-Object { "$_" } }
if (-not $Quiet) { "built $exe" }

& $exe $TestArgs.Split(' ', [System.StringSplitOptions]::RemoveEmptyEntries) 2>&1 | ForEach-Object { "$_" }
exit $LASTEXITCODE
