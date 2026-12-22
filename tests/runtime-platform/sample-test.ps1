<#
.SYNOPSIS
    Builds and runs a sample app's windowless test: dilc compiles every .dil in
    samples\<Sample>\ and every control of the chosen style, and
    tests\runtime-platform\<Sample>-sample-test.cpp drives the app frame by frame, with
    no window -- the same component the phone runs, with nothing added.

.EXAMPLE
    .\tests\runtime-platform\sample-test.ps1 -Sample notes
    .\tests\runtime-platform\sample-test.ps1 -Sample notes -Quiet

    Uses the dilc the last build made. Scratch output goes to
    build\<Sample>-sample-test.
#>
[CmdletBinding()]
param(
    [Parameter(Mandatory = $true)] [string] $Sample,
    [string] $Style = 'material',
    [switch] $Quiet,
    # Build toolsdil-v11<Sample>-probe.cpp instead of the test.
    [switch] $Probe
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$here = $PSScriptRoot
$Name = if ($Probe) { "$Sample-probe" } else { "$Sample-sample-test" }
$work = Join-Path $root "build\$Name"
$gen  = Join-Path $work 'gen'
New-Item -ItemType Directory -Force -Path $gen | Out-Null

$dilc = Join-Path $root 'build\dilc\bin\dilc.exe'
if (-not (Test-Path $dilc)) { throw "no dilc at $dilc; build first" }
$controls = Join-Path $root 'dil\controls'

# What the sample's dil_app() asks dilc for: --accessibility when it says
# ACCESSIBILITY (dil/cmake/dil_a11y.cmake), else its Accessible.* are left out
# with a warning, which this test counts as a failure.
$appArgs = @()
$cm = Join-Path $root "samples\$Sample\CMakeLists.txt"
if ((Test-Path $cm) -and ((Get-Content $cm -Raw) -match '(?m)^\s*ACCESSIBILITY\b')) { $appArgs += '--accessibility' }

# Every control of the style; the ones the sample does not use cost a compile.
& (Join-Path $root 'tests\controls-core\gen-controls.ps1') -Dilc $dilc -Out $gen -Style $Style -Extra $appArgs
$gens = @(Get-ChildItem $gen -Filter '*.dil.cpp' | ForEach-Object { $_.FullName })
$own  = @()

$dir = Join-Path $root "samples\$Sample"
if (-not (Test-Path (Join-Path $dir "$Sample.dil"))) { throw "no sample at $dir" }
foreach ($d in (Get-ChildItem $dir -Filter '*.dil')) {
    $prev = $ErrorActionPreference
    $ErrorActionPreference = 'Continue'
    $log = (& $dilc $d.FullName -o $gen --controls $controls --style $Style @appArgs 2>&1 |
            ForEach-Object { "$_" } | Out-String).Trim()
    $code = $LASTEXITCODE
    $ErrorActionPreference = $prev
    if ($code -ne 0) { $log; throw "dilc failed on $($d.Name)" }
    # A sample is meant to compile without a word from dilc.
    if ($log) { $log; throw "dilc warned about $($d.Name)" }
    $own += (Join-Path $gen ($d.Name + '.cpp'))
}

$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs = & $vswhere -latest -products * -property installationPath
$vcvars = Join-Path $vs 'VC\Auxiliary\Build\vcvars64.bat'
$exe = Join-Path $work "$Name.exe"

$runtime = @('dil', 'dil_input', 'dil_tap', 'dil_drag', 'dil_pinch', 'dil_wheel', 'dil_mousearea',
             'dil_focus', 'dil_item', 'dil_row', 'dil_flow', 'dil_grid', 'dil_stack',
             'dil_anim', 'dil_easing', 'dil_animation', 'dil_anim_group', 'dil_anim_property',
             'dil_anim_action', 'dil_anim_spring', 'dil_anim_smoothed', 'dil_behavior',
             'dil_anim_anchor', 'dil_anim_parent', 'dil_view_transition',
             'dil_textbuffer', 'dil_validator', 'dil_textinput', 'dil_input_mask', 'dil_file_dialog', 'dil_pick', 'dil_drop', 'dil_flick', 'dil_fling',
             'dil_scrollbar', 'dil_builtins', 'dil_log', 'dil_unicode', 'dil_regex', 'dil_i18n', 'dil_date', 'dil_a11y', 'dil_screen', 'dil_settings', 'dil_window',
             'dil_fontelems', 'dil_timer', 'dil_model', 'dil_loader', 'dil_created', 'dil_signal', 'dil_view',
             'dil_shape', 'dil_shape_ext', 'dil_shader_effect', 'dil_effects', 'dil_perspective', 'dil_pathview', 'dil_table', 'dil_tree', 'dil_checkgroup', 'dil_popup', 'dil_tip',
             'dil_swipe', 'dil_nav', 'dil_image', 'dil_png', 'dil_inflate', 'dil_jpeg', 'dil_gif') |
    ForEach-Object { Join-Path $root "dil\runtime\$_.cpp" }
$render  = Get-ChildItem (Join-Path $root 'dil\render') -Filter '*.cpp' | ForEach-Object { $_.FullName }
$support = @(Join-Path $root 'dil\support\dil_desktop.cpp')

$gens = @($gens | Where-Object { $own -notcontains $_ })
$srcs = @((Join-Path $here "$Name.cpp")) + $own + $gens + $runtime + $render + $support

$cl = "cl /nologo /std:c++17 /EHsc /W4 /O2 /D_CRT_SECURE_NO_WARNINGS /I$root /I$gen " +
      ($srcs -join ' ') + " /Fe$exe /Fo$work\ /link /INCREMENTAL:NO opengl32.lib user32.lib"

$bat = Join-Path $work 'build.bat'
Set-Content -Path $bat -Encoding ASCII -Value @('@echo off', "call `"$vcvars`" >nul 2>&1", $cl)
$out = & cmd /c $bat 2>&1
if ($LASTEXITCODE -ne 0) {
    $out | Where-Object { "$_" -match 'error' } | ForEach-Object { "$_" }
    throw 'the test did not build'
}
$ours = $out | Where-Object { "$_" -match 'warning' -and "$_" -notmatch 'third_party' }
if ($ours -and -not $Quiet) { $ours | ForEach-Object { "$_" } }
if (-not $Quiet) { "built $exe" }

& $exe 2>&1 | ForEach-Object { "$_" }
exit $LASTEXITCODE
