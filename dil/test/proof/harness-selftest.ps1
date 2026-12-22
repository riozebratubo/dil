<#
.SYNOPSIS
    builds and runs harness_selftest_test.cpp
    against harness-selftest.dil -- the id/role/name/text selectors, tap(),
    advance() and back(), which the ported v9/v11/v14 suites never exercise
    (they reach everything through typed accessors instead).

.EXAMPLE
    .\dil\test\proof\harness-selftest.ps1
#>
[CmdletBinding()]
param([string] $Style = 'material', [switch] $Quiet)

$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent (Split-Path -Parent (Split-Path -Parent $PSScriptRoot))
$here = $PSScriptRoot
$work = Join-Path $root "build\harness-selftest-$Style"
$gen  = Join-Path $work 'gen'
New-Item -ItemType Directory -Force -Path $gen | Out-Null

$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs = & $vswhere -latest -products * -property installationPath
$hostCmake = Join-Path $vs 'Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe'
$vcvars = Join-Path $vs 'VC\Auxiliary\Build\vcvars64.bat'

$dilc = Join-Path $root 'build\dilc\bin\dilc.exe'
if (-not (Test-Path $dilc)) {
    # No app has built the shared framework yet: dil/CMakeLists.txt doubles as
    # its own tiny standalone project for exactly this (it builds nothing but
    # dilc, at the same build\dilc every app build shares), so build that
    # instead of just failing here.
    $fwWork = Join-Path $root 'build\dil-framework'
    & $hostCmake -S (Join-Path $root 'dil') -B $fwWork | Out-Null
    if ($LASTEXITCODE -ne 0) { throw 'could not configure the DIL framework build' }
    & $hostCmake --build $fwWork --config Release | Out-Null
    if ($LASTEXITCODE -ne 0) { throw 'could not build dilc' }
    if (-not (Test-Path $dilc)) { throw "no dilc at $dilc after building the framework" }
}
$controls = Join-Path $root 'dil\controls'

# role: and name: find only what keeps its Accessible.* (dil_app ACCESSIBILITY),
# so the screen and its controls are compiled with it.
. (Join-Path $root 'tests\harness\dil-cl.ps1')   # Invoke-DilCl, Get-DilControls: the runtime's objects are shared
# The controls are generated once per style into build\dt-objs, for every suite.
$ctlGen = Get-DilControls -Dilc $dilc -Style $Style -Extra '--accessibility'
Clear-DilControlsCopy -Gen $gen -Controls $ctlGen
$gens = @(Get-ChildItem $ctlGen -Filter '*.dil.cpp' | ForEach-Object { $_.FullName })

& $dilc (Join-Path $here 'harness-selftest.dil') -o $gen --controls $controls --style $Style --accessibility
if ($LASTEXITCODE -ne 0) { throw 'dilc failed on harness-selftest.dil' }
$own  = @(Join-Path $gen 'harness-selftest.dil.cpp')
$gens = @($gens | Where-Object { $own -notcontains $_ })

$exe = Join-Path $work 'harness-selftest.exe'

$runtime = @('dil', 'dil_input', 'dil_tap', 'dil_drag', 'dil_pinch', 'dil_wheel', 'dil_mousearea',
             'dil_focus', 'dil_item', 'dil_row', 'dil_flow', 'dil_grid', 'dil_stack',
             'dil_anim', 'dil_easing', 'dil_animation', 'dil_anim_group', 'dil_anim_property',
             'dil_anim_action', 'dil_anim_spring', 'dil_anim_smoothed', 'dil_behavior',
             'dil_anim_anchor', 'dil_anim_parent', 'dil_view_transition',
             'dil_textbuffer', 'dil_validator', 'dil_textinput', 'dil_input_mask', 'dil_file_dialog', 'dil_pick', 'dil_drop', 'dil_flick', 'dil_fling',
             'dil_scrollbar', 'dil_builtins', 'dil_log', 'dil_unicode', 'dil_regex', 'dil_i18n', 'dil_date', 'dil_a11y', 'dil_screen', 'dil_settings', 'dil_window', 'dil_fontelems', 'dil_timer', 'dil_after', 'dil_model',
             'dil_loader', 'dil_created', 'dil_signal', 'dil_view', 'dil_shape', 'dil_shape_ext', 'dil_shader_effect', 'dil_effects', 'dil_perspective', 'dil_pathview', 'dil_table', 'dil_tree', 'dil_checkgroup', 'dil_popup', 'dil_tip', 'dil_swipe', 'dil_nav',
             'dil_image', 'dil_png', 'dil_inflate', 'dil_jpeg', 'dil_gif', 'dil_reflect') |
    ForEach-Object { Join-Path $root "dil\runtime\$_.cpp" }
$render  = Get-ChildItem (Join-Path $root 'dil\render') -Filter '*.cpp' | ForEach-Object { $_.FullName }
$support = @(Join-Path $root 'dil\support\dil_desktop.cpp')
$dtest   = @('dil_test', 'dil_test_loop', 'dil_test_main', 'dil_test_screen', 'dil_test_find') |
    ForEach-Object { Join-Path $root "dil\test\$_.cpp" }

$srcs = @((Join-Path $here 'harness_selftest_test.cpp')) + $own + $gens + $runtime + $render + $support + $dtest
$def  = '/DDIL_STYLE_' + $Style.ToUpper() + ' /DDIL_TEST_HOOKS'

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

& $exe 2>&1 | ForEach-Object { "$_" }
exit $LASTEXITCODE
