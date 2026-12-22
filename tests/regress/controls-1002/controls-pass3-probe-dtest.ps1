<#
.SYNOPSIS
    Builds and runs controls_pass3_probe_dtest.cpp: the controls-review
    PASS-3 findings of 2026-10-02 (a self-closed swipe row leaving the back
    key eaten, a non-modal drawer swallowing outside presses; a suspected
    menu-width divergence was CLEARED by the third check, kept as a
    regression). The failing checks state the CORRECT behaviour: a FAIL on
    8777780 is the finding confirmed, and once fixed this is the regression
    suite. The screen compiles against dil/controls with the material style.

.EXAMPLE
    .\tests\regress\controls-1002\controls-pass3-probe-dtest.ps1
#>
[CmdletBinding()]
param([switch] $Quiet)

$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent (Split-Path -Parent (Split-Path -Parent $PSScriptRoot))
$here = $PSScriptRoot
$work = Join-Path $root 'build\controls-pass3-probe-dtest'
$gen  = Join-Path $work 'gen'
New-Item -ItemType Directory -Force -Path $gen | Out-Null

# The canonical dilc first (build\dilc, the ExternalProject every app build
# refreshes); the per-ABI copies go stale and are only a fallback.
$dilc = if ($env:DILC) { $env:DILC } else { Join-Path $root 'build\dilc\bin\dilc.exe' }
if (-not (Test-Path $dilc)) { $dilc = Join-Path $root 'build\dilc\bin\dilc.exe' }
if (-not (Test-Path $dilc)) { $dilc = Join-Path $root 'build\dilc\bin\dilc.exe' }
if (-not (Test-Path $dilc)) { throw "no dilc at $dilc; build first (.\build.ps1)" }

# The shipped controls compile like any other .dil, as dil_add_ui() compiles
# them: every common/ file not shadowed by the style's own, plus the style's.
$ctlRoot = Join-Path $root 'dil\controls'
$style   = 'material'
$ctl     = @(Get-ChildItem (Join-Path $ctlRoot $style) -Filter '*.dil')
$named   = $ctl | ForEach-Object { $_.Name }
$ctl    += Get-ChildItem (Join-Path $ctlRoot 'common') -Filter '*.dil' |
               Where-Object { $named -notcontains $_.Name }

foreach ($f in @((Get-Item (Join-Path $here 'controls-pass3-probe.dil'))) + $ctl) {
    & $dilc $f.FullName -o $gen --controls $ctlRoot --style $style
    if ($LASTEXITCODE -ne 0) { throw "dilc failed on $($f.Name)" }
}
# The screen plus every control and the theme dilc emitted beside it.
$own = Get-ChildItem $gen -Filter '*.cpp' | ForEach-Object { $_.FullName }

$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs = & $vswhere -latest -products * -property installationPath
$vcvars = Join-Path $vs 'VC\Auxiliary\Build\vcvars64.bat'

$exe = Join-Path $work 'controls-pass3-probe-dtest.exe'

$runtime = @('dil', 'dil_input', 'dil_tap', 'dil_drag', 'dil_pinch', 'dil_wheel', 'dil_mousearea',
             'dil_focus', 'dil_item', 'dil_row', 'dil_flow', 'dil_grid', 'dil_stack',
             'dil_anim', 'dil_easing', 'dil_animation', 'dil_anim_group', 'dil_anim_property',
             'dil_anim_action', 'dil_anim_spring', 'dil_anim_smoothed', 'dil_behavior',
             'dil_anim_anchor', 'dil_anim_parent', 'dil_view_transition',
             'dil_textbuffer', 'dil_validator', 'dil_textinput', 'dil_input_mask',
             'dil_file_dialog', 'dil_pick', 'dil_drop', 'dil_flick', 'dil_fling',
             'dil_scrollbar', 'dil_builtins', 'dil_log', 'dil_unicode', 'dil_regex', 'dil_i18n', 'dil_date',
             'dil_a11y', 'dil_screen', 'dil_settings', 'dil_window', 'dil_fontelems',
             'dil_timer', 'dil_after', 'dil_model', 'dil_loader', 'dil_created', 'dil_signal', 'dil_view',
             'dil_shape', 'dil_shape_ext', 'dil_shader_effect', 'dil_effects', 'dil_perspective', 'dil_pathview', 'dil_table', 'dil_tree', 'dil_reflect',
             'dil_checkgroup', 'dil_popup', 'dil_swipe', 'dil_nav', 'dil_tip', 'dil_glow',
             'dil_toast', 'dil_image', 'dil_gif', 'dil_png', 'dil_jpeg', 'dil_inflate') |
    ForEach-Object { Join-Path $root "dil\runtime\$_.cpp" }
$render  = Get-ChildItem (Join-Path $root 'dil\render') -Filter '*.cpp' | ForEach-Object { $_.FullName }
$support = @(Join-Path $root 'dil\support\dil_desktop.cpp')
$dtest   = @('dil_test', 'dil_test_loop', 'dil_test_main', 'dil_test_screen', 'dil_test_find') |
    ForEach-Object { Join-Path $root "dil\test\$_.cpp" }

$srcs = @((Join-Path $here 'controls_pass3_probe_dtest.cpp')) + $own + $runtime + $render + $support + $dtest
$def  = '/DDIL_TEST_HOOKS'

$cl = "cl /nologo /std:c++17 /EHsc /W4 /O2 /D_CRT_SECURE_NO_WARNINGS $def /I$root /I$gen " +
      ($srcs -join ' ') + " /Fe$exe /Fo$work\ /link /INCREMENTAL:NO opengl32.lib user32.lib"

$bat = Join-Path $work 'build.bat'
Set-Content -Path $bat -Encoding ASCII -Value @('@echo off', "call `"$vcvars`" >nul 2>&1", $cl)
$out = & cmd /c $bat 2>&1
if ($LASTEXITCODE -ne 0) {
    $out | Where-Object { "$_" -match 'error' } | ForEach-Object { "$_" }
    throw 'the test did not build'
}

& $exe
exit $LASTEXITCODE
