<#
.SYNOPSIS
    Builds and runs audio_element_dtest.cpp -- a screen holding
    Audio, MediaPlayer and SoundEffect, compiled by dilc with --module audio and
    driven headless through dil::test::Screen, the mixer rendering offline.

.EXAMPLE
    .\tests\media-audio\audio-element-test.ps1
    .\tests\media-audio\audio-element-test.ps1 -NoBuildDilc
#>
[CmdletBinding()]
param([switch] $Quiet, [switch] $NoBuildDilc, [string] $Style = 'material', [string] $TestArgs = '')

$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$here = $PSScriptRoot
$work = Join-Path $root 'build\dil-audio-element'
$gen  = Join-Path $work 'gen'
New-Item -ItemType Directory -Force -Path $gen | Out-Null

$dilc = Join-Path $root 'build\dilc-host\dilc.exe'
if (-not $NoBuildDilc) {
    & (Join-Path $root 'tests\net-req\req-build-dilc.ps1') -Quiet:$Quiet
}
if (-not (Test-Path $dilc)) { throw "no dilc at $dilc" }

$controls = Join-Path $root 'dil\controls'
& (Join-Path $root 'tests\controls-core\gen-controls.ps1') -Dilc $dilc -Out $gen -Style $Style
foreach ($f in Get-ChildItem (Join-Path $controls 'audio') -Filter *.dil) {
    & $dilc $f.FullName -o $gen --controls $controls --style $Style --module audio
    if ($LASTEXITCODE -ne 0) { throw "dilc did not compile $($f.Name)" }
}
$dil = Join-Path $here 'audio_element.dil'
& $dilc $dil -o $gen --controls $controls --style $Style --module audio
if ($LASTEXITCODE -ne 0) { throw 'dilc did not compile audio_element.dil' }

$own  = @(Join-Path $gen 'audio_element.dil.cpp')
$gens = @(Get-ChildItem $gen -Filter '*.dil.cpp' | ForEach-Object { $_.FullName } | Where-Object { $own -notcontains $_ })

$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs      = & $vswhere -latest -products * -property installationPath
$vcvars  = Join-Path $vs 'VC\Auxiliary\Build\vcvars64.bat'

$exe = Join-Path $work 'audio-element-test.exe'

# The runtime tests\net-http\ws-element-test.ps1 links, less dil::net.
$runtime = @('dil', 'dil_input', 'dil_tap', 'dil_drag', 'dil_pinch', 'dil_wheel', 'dil_mousearea',
             'dil_focus', 'dil_item', 'dil_row', 'dil_flow', 'dil_grid', 'dil_stack',
             'dil_anim', 'dil_easing', 'dil_animation', 'dil_anim_group', 'dil_anim_property',
             'dil_anim_action', 'dil_anim_spring', 'dil_anim_smoothed', 'dil_behavior',
             'dil_anim_anchor', 'dil_anim_parent', 'dil_view_transition',
             'dil_textbuffer', 'dil_validator', 'dil_textinput', 'dil_input_mask', 'dil_file_dialog', 'dil_pick', 'dil_drop', 'dil_flick',
             'dil_fling', 'dil_scrollbar', 'dil_builtins', 'dil_log', 'dil_unicode', 'dil_regex', 'dil_i18n', 'dil_date', 'dil_a11y', 'dil_screen',
             'dil_settings', 'dil_window', 'dil_fontelems', 'dil_timer', 'dil_after', 'dil_model',
             'dil_loader', 'dil_created', 'dil_signal', 'dil_view', 'dil_shape', 'dil_shape_ext', 'dil_shader_effect', 'dil_effects', 'dil_perspective', 'dil_pathview', 'dil_table',
             'dil_tree', 'dil_checkgroup', 'dil_popup', 'dil_tip', 'dil_swipe', 'dil_nav',
             'dil_image', 'dil_png', 'dil_inflate', 'dil_jpeg', 'dil_gif', 'dil_reflect', 'dil_wav') |
    ForEach-Object { Join-Path $root "dil\runtime\$_.cpp" }
$audio = @('dil_audio', 'dil_audio_mix', 'dil_audio_decode', 'dil_audio_player', 'dil_audio_clip',
           'dil_audio_record', 'dil_audio_objects', 'dil_audio_win32', 'dil_audio_focus_none') |
    ForEach-Object { Join-Path $root "dil\audio\$_.cpp" }
$plat    = @(Join-Path $root 'dil\platform\dil_platform_desktop.cpp')
$render  = Get-ChildItem (Join-Path $root 'dil\render') -Filter '*.cpp' | ForEach-Object { $_.FullName }
$support = @(Join-Path $root 'dil\support\dil_desktop.cpp')
$dtest   = @('dil_test', 'dil_test_loop', 'dil_test_screen', 'dil_test_find') |
    ForEach-Object { Join-Path $root "dil\test\$_.cpp" }

$srcs = @((Join-Path $here 'audio_element_dtest.cpp')) + $own + $gens + $runtime + $audio + $plat + $render + $support + $dtest
$def  = '/DDIL_STYLE_' + $Style.ToUpper() + ' /DDIL_TEST_HOOKS /DDIL_AUDIO=1 /DDIL_AUDIO_RECORD=1'

$cl = "cl /nologo /std:c++17 /EHsc /W3 /O2 /utf-8 /D_CRT_SECURE_NO_WARNINGS $def " +
      "/I$root /I$gen /I$here " +
      ($srcs -join ' ') + " /Fe$exe /Fo$work\ /link /INCREMENTAL:NO opengl32.lib user32.lib"

$bat = Join-Path $work 'build.bat'
Set-Content -Path $bat -Encoding ASCII -Value @('@echo off', "call `"$vcvars`" >nul 2>&1", $cl)
$out = & cmd /c $bat 2>&1
if ($LASTEXITCODE -ne 0) {
    $out | Where-Object { "$_" -match 'error' } | Select-Object -First 30 | ForEach-Object { "$_" }
    throw 'the test did not build'
}
if (-not $Quiet) { "built $exe" }

Push-Location $root
try {
    & $exe $TestArgs.Split(' ', [System.StringSplitOptions]::RemoveEmptyEntries) 2>&1 | ForEach-Object { "$_" }
    $code = $LASTEXITCODE
} finally { Pop-Location }
exit $code
