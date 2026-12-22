<#
.SYNOPSIS
    fix round `s1` follow-ups (2026-10-20): builds and runs s1_dtest.cpp on
    s1_screen.dil -- a Binding on the component's own property switches and
    restores; a MouseEvent handed to a function lets a press through. A copy of tests\regress\dtest-run.ps1
    with this folder's names and the dilc as a parameter (default the s1
    agent's build\fix1019-s1\dilc.exe). Output in build\fix1019-s1\dtest\.

.EXAMPLE
    pwsh -File tests\regress\compiler-1019\s1\fix\dtest\s1-dtest.ps1
    pwsh -File tests\regress\compiler-1019\s1\fix\dtest\s1-dtest.ps1 -Dilc build\dilc\bin\dilc.exe
#>
[CmdletBinding()]
param(
    [string] $Dilc = 'build\fix1019-s1\dilc.exe',
    [string] $Dil = 's1_screen.dil',
    [string] $Cpp = 's1_dtest.cpp',
    [string] $Style = 'material',
    [switch] $Accessibility
)

$ErrorActionPreference = 'Stop'

$root = '.'
$here = $PSScriptRoot
$Dir  = 's1'
$work = Join-Path $root 'build\fix1019-s1\dtest'
$gen  = Join-Path $work 'gen'
New-Item -ItemType Directory -Force -Path $gen | Out-Null

$dilc = if ([IO.Path]::IsPathRooted($Dilc)) { $Dilc } else { Join-Path $root $Dilc }
if (-not (Test-Path $dilc)) { throw "no dilc at $dilc; build first" }

$ctlRoot = Join-Path $root 'dil\controls'
$ctl     = @(Get-ChildItem (Join-Path $ctlRoot $Style) -Filter '*.dil')
$named   = $ctl | ForEach-Object { $_.Name }
$ctl    += Get-ChildItem (Join-Path $ctlRoot 'common') -Filter '*.dil' |
               Where-Object { $named -notcontains $_.Name }

foreach ($f in @((Get-Item (Join-Path $here $Dil))) + $ctl) {
    $extra = @()
    if ($Accessibility) { $extra += '--accessibility' }
    & $dilc $f.FullName -o $gen --controls $ctlRoot --style $Style @extra
    if ($LASTEXITCODE -ne 0) { throw "dilc failed on $($f.Name)" }
}
$own = Get-ChildItem $gen -Filter '*.cpp' | ForEach-Object { $_.FullName }

$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs = & $vswhere -latest -products * -property installationPath
$vcvars = Join-Path $vs 'VC\Auxiliary\Build\vcvars64.bat'

$exe = Join-Path $work "$Dir-dtest.exe"

$runtime = @('dil', 'dil_input', 'dil_tap', 'dil_drag', 'dil_pinch', 'dil_wheel', 'dil_mousearea',
             'dil_focus', 'dil_item', 'dil_row', 'dil_flow', 'dil_grid', 'dil_stack',
             'dil_anim', 'dil_easing', 'dil_animation', 'dil_anim_group', 'dil_anim_property',
             'dil_anim_action', 'dil_anim_spring', 'dil_anim_smoothed', 'dil_behavior',
             'dil_anim_anchor', 'dil_anim_parent', 'dil_view_transition',
             'dil_textbuffer', 'dil_validator', 'dil_textinput', 'dil_input_mask',
             'dil_file_dialog', 'dil_pick', 'dil_drop', 'dil_flick', 'dil_fling',
             'dil_scrollbar', 'dil_builtins', 'dil_log', 'dil_unicode', 'dil_regex', 'dil_i18n',
             'dil_a11y', 'dil_screen', 'dil_settings', 'dil_window', 'dil_fontelems',
             'dil_timer', 'dil_after', 'dil_model', 'dil_loader', 'dil_created', 'dil_signal', 'dil_view',
             'dil_shape', 'dil_shape_ext', 'dil_shader_effect', 'dil_effects', 'dil_perspective', 'dil_pathview', 'dil_table', 'dil_tree', 'dil_reflect',
             'dil_checkgroup', 'dil_popup', 'dil_swipe', 'dil_nav', 'dil_tip', 'dil_glow', 'dil_material',
             'dil_toast', 'dil_date', 'dil_image', 'dil_gif', 'dil_png', 'dil_png_write', 'dil_jpeg_write', 'dil_deflate', 'dil_jpeg', 'dil_inflate') |
    ForEach-Object { Join-Path $root "dil\runtime\$_.cpp" }
$render  = Get-ChildItem (Join-Path $root 'dil\render') -Filter '*.cpp' | ForEach-Object { $_.FullName }
# The dynamic-colour engine and the material-color-utilities it sits on: the
# materialyou theme links them (-Style materialyou).
if ($Style -eq 'materialyou') {
    $render += Get-ChildItem (Join-Path $root 'dil\color') -Filter '*.cpp' | ForEach-Object { $_.FullName }
    $render += Get-ChildItem (Join-Path $root 'dil\third_party\mcu') -Recurse -Filter '*.cc' | ForEach-Object { $_.FullName }
}
$support = @((Join-Path $root 'dil\support\dil_desktop.cpp'), (Join-Path $root 'dil\support\dil_desktop_win32.cpp'),
             (Join-Path $root 'dil\support\dil_drop_win32.cpp'))
$dtest   = @('dil_test', 'dil_test_loop', 'dil_test_main', 'dil_test_screen', 'dil_test_find', 'dil_test_grab') |
    ForEach-Object { Join-Path $root "dil\test\$_.cpp" }

$srcs = @((Join-Path $here $Cpp)) + $own + $runtime + $render + $support + $dtest
$def  = '/DDIL_TEST_HOOKS /DNOMINMAX'   # NOMINMAX: dil_test_grab.cpp and <windows.h>
if ($Accessibility) { $def += ' /DDIL_ACCESSIBILITY=1' }

$cl = "cl /nologo /std:c++17 /EHsc /W4 /O2 /D_CRT_SECURE_NO_WARNINGS $def /I$root /I$gen " +
      ($srcs -join ' ') + " /Fe$exe /Fo$work\ /link /INCREMENTAL:NO opengl32.lib user32.lib gdi32.lib ole32.lib shell32.lib"

$bat = Join-Path $work 'build.bat'
Set-Content -Path $bat -Encoding ASCII -Value @('@echo off', "call `"$vcvars`" >nul 2>&1", $cl)
$out = & cmd /c $bat 2>&1
if ($LASTEXITCODE -ne 0) {
    $out | Where-Object { "$_" -match 'error' } | ForEach-Object { "$_" }
    throw 'the test did not build'
}

& $exe
exit $LASTEXITCODE
