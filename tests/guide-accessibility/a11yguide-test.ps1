<#
.SYNOPSIS
    docs/ACCESSIBILITY.md, "Testing it": builds and runs a11yguide_dtest.cpp --
    samples/a11yguide's steps driven headless, the accessibility tree read with
    dil::a11y::tree() as every platform bridge reads it.

    Modelled on tests\controls-a11y\overlay-a11y-test.ps1. Uses the dilc already
    built at build\dilc-host (it does not rebuild it). The sample's ICONS are
    not installed in this hand-made build, so the icons chosen at run time log
    "there is no such image"; the tree does not care. Last run's output:
    a11yguide-test-output.txt (4 passed, 2026-10-19).

.EXAMPLE
    .\tests\guide-accessibility\a11yguide-test.ps1
#>
[CmdletBinding()]
param([switch] $Quiet, [string] $Style = 'material', [string] $TestArgs = '')

$ErrorActionPreference = 'Stop'

$root   = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$here   = $PSScriptRoot
$sample = Join-Path $root 'samples\a11yguide'
$work   = Join-Path $root 'build\docs-a11yguide-test'
$gen    = Join-Path $work 'gen'
New-Item -ItemType Directory -Force -Path $gen | Out-Null

$dilc = Join-Path $root 'build\dilc-host\dilc.exe'
if (-not (Test-Path $dilc)) { throw "no dilc at $dilc" }

$controls = Join-Path $root 'dil\controls'
# The guide is about accessibility: the screens and every control keep their
# Accessible.* (dil_app ACCESSIBILITY does the same for the app).
. (Join-Path $root 'tests\harness\dil-cl.ps1')   # Invoke-DilCl, Get-DilControls: the runtime's objects are shared

# The controls are generated once per style into build\dt-objs, for every suite; a copy an

# older run generated here would shadow them on /I$gen.

$ctlGen = Get-DilControls -Dilc $dilc -Style $Style -Extra '--accessibility'
Clear-DilControlsCopy -Gen $gen -Controls $ctlGen


$own = @()
foreach ($f in 'step1_bare', 'step3_grouped', 'step7_controls', 'player_button', 'volume_bar') {
    & $dilc (Join-Path $sample "$f.dil") -o $gen --controls $controls --style $Style --accessibility
    if ($LASTEXITCODE -ne 0) { throw "dilc did not compile $f.dil" }
    $own += (Join-Path $gen "$f.dil.cpp")
}
$gens = @(Get-ChildItem $ctlGen -Filter '*.dil.cpp' | ForEach-Object { $_.FullName })

$exe = Join-Path $work 'a11yguide-test.exe'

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
             'dil_image', 'dil_vicon', 'dil_png', 'dil_png_write', 'dil_jpeg_write', 'dil_deflate', 'dil_inflate', 'dil_jpeg', 'dil_gif', 'dil_reflect', 'dil_wav') |
    ForEach-Object { Join-Path $root "dil\runtime\$_.cpp" }
$plat    = @(Join-Path $root 'dil\platform\dil_platform_desktop.cpp')
$render  = Get-ChildItem (Join-Path $root 'dil\render') -Filter '*.cpp' | ForEach-Object { $_.FullName }
$support = @((Join-Path $root 'dil\support\dil_desktop.cpp'), (Join-Path $root 'dil\support\dil_desktop_win32.cpp'),
             (Join-Path $root 'dil\support\dil_drop_win32.cpp'), (Join-Path $root 'dil\support\dil_win32_uia.cpp'))
$dtest   = @('dil_test', 'dil_test_loop', 'dil_test_screen', 'dil_test_find', 'dil_test_grab') |
    ForEach-Object { Join-Path $root "dil\test\$_.cpp" }

$srcs = @((Join-Path $here 'a11yguide_dtest.cpp')) + $own + $gens + $runtime + $plat + $render + $support + $dtest
$def  = '/DDIL_STYLE_' + $Style.ToUpper() + ' /DDIL_TEST_HOOKS /DDIL_ACCESSIBILITY=1'

$cl = "cl /nologo /std:c++20 /EHsc /W3 /O2 /utf-8 /D_CRT_SECURE_NO_WARNINGS /DNOMINMAX $def " +
      "/I$root /I$gen /I$ctlGen /I$here " +
      ($srcs -join ' ') + " /Fe$exe /Fo$work\ /link /INCREMENTAL:NO opengl32.lib user32.lib gdi32.lib ole32.lib shell32.lib oleaut32.lib uiautomationcore.lib"

$out = Invoke-DilCl $cl -Work $work
$code = $LASTEXITCODE
$out | ForEach-Object { "$_" } | Set-Content -Path (Join-Path $work 'build.log') -Encoding UTF8
if ($code -ne 0) {
    $out | Where-Object { "$_" -match 'error' } | Select-Object -First 30 | ForEach-Object { Write-Host "$_" }
    Write-Host "full log: $(Join-Path $work 'build.log')"
    throw 'the test did not build'
}
if (-not $Quiet) { "built $exe" }

Push-Location $root
try {
    & $exe $TestArgs.Split(' ', [System.StringSplitOptions]::RemoveEmptyEntries) 2>&1 | ForEach-Object { "$_" }
    $code = $LASTEXITCODE
} finally { Pop-Location }
exit $code
