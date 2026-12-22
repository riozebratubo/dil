<#
.SYNOPSIS
    Builds and runs one of the dil-strings windowless screen tests (a copy of
    dil-v10's runner): dilc compiles tests\text-strings\<Name>.dil and every
    control of the chosen style, and <Name>.cpp drives the screen frame by
    frame, with no window. -Regex builds it as a REGEX app.

.EXAMPLE
    .\tests\text-strings\screen-test.ps1 -Name strings-screen
    .\tests\text-strings\screen-test.ps1 -Name regex-screen -Regex

    Uses the dilc the last build made. Scratch output goes to
    build\<Name>-<style>. The test sees DIL_STYLE_SIMPLE or
    DIL_STYLE_MATERIAL defined.
#>
[CmdletBinding()]
param(
    [Parameter(Mandatory = $true)] [string] $Name,
    [string] $Style = 'material',
    [switch] $Quiet,
    [string[]] $Also = @(),
    # A manifest of "name<TAB>file" lines: SVGs compiled with `dilc --compile-icons`
    # and linked in, as ICONS does in an app.
    [string] $Icons = '',
    # The app says REGEX: dilc is told (--regex) and the parser and interpreter
    # are linked, so RegExp() may take a pattern made while running.
    [switch] $Regex
)

$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$here = $PSScriptRoot
$work = Join-Path $root "build\$Name-$Style"
$gen  = Join-Path $work 'gen'
New-Item -ItemType Directory -Force -Path $gen | Out-Null

$dilc = if ($env:DILC) { $env:DILC } else { Join-Path $root 'build\dilc\bin\dilc.exe' }
# An array however many it holds: `if` would hand back a lone string, and
# splatting a string passes it a character at a time.
[string[]] $regexArgs = @()
if ($Regex) { $regexArgs = @('--regex') }
if (-not (Test-Path $dilc)) { throw "no dilc at $dilc; build first" }
$controls = Join-Path $root 'dil\controls'

# Every control of the style; the ones the screen does not use cost a compile.
& (Join-Path $root 'tests\controls-core\gen-controls.ps1') -Dilc $dilc -Out $gen -Style $Style
$gens = @(Get-ChildItem $gen -Filter '*.dil.cpp' | ForEach-Object { $_.FullName })
$own  = @()

foreach ($d in @("$Name.dil") + $Also) {
    $prev = $ErrorActionPreference
    $ErrorActionPreference = 'Continue'
    $log = (& $dilc (Join-Path $here $d) -o $gen --controls $controls --style $Style @regexArgs 2>&1 |
            ForEach-Object { "$_" } | Out-String).Trim()
    $code = $LASTEXITCODE
    $ErrorActionPreference = $prev
    if ($code -ne 0) { $log; throw "dilc failed on $d" }
    if ($log -and -not $Quiet) { $log }
    # -Also may name a .dil outside this directory; what dilc wrote is named
    # after the file itself.
    $own += (Join-Path $gen ((Split-Path $d -Leaf) + '.cpp'))
}

if ($Icons) {
    # dilc reports on stderr; under Windows PowerShell 5.1 that is an error while
    # $ErrorActionPreference is Stop, as in the loop above.
    $prev = $ErrorActionPreference
    $ErrorActionPreference = 'Continue'
    $log = (& $dilc --compile-icons $Icons -o $gen 2>&1 | ForEach-Object { "$_" } | Out-String).Trim()
    $code = $LASTEXITCODE
    $ErrorActionPreference = $prev
    if ($code -ne 0) { $log; throw 'dilc --compile-icons failed' }
    if ($log -and -not $Quiet) { $log }
    $own += (Join-Path $gen 'dil_icons.cpp')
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
             'dil_scrollbar', 'dil_builtins', 'dil_builtins_collate', 'dil_collate', 'dil_collate_root', 'dil_log', 'dil_unicode', 'dil_regex', 'dil_i18n', 'dil_date', 'dil_a11y', 'dil_screen', 'dil_settings', 'dil_window', 'dil_fontelems', 'dil_timer', 'dil_model',
             'dil_loader', 'dil_created', 'dil_signal', 'dil_view', 'dil_shape', 'dil_shape_ext', 'dil_shader_effect', 'dil_effects', 'dil_perspective', 'dil_vicon', 'dil_pathview', 'dil_table', 'dil_tree', 'dil_checkgroup', 'dil_popup', 'dil_tip', 'dil_swipe', 'dil_nav',
             # v10: a control can show a picture (an icon), so the decoders come too.
             'dil_image', 'dil_png', 'dil_inflate', 'dil_jpeg', 'dil_gif') |
    ForEach-Object { Join-Path $root "dil\runtime\$_.cpp" }
# material2 draws its shadows with RectangularGlow and Material.*, which are
# their own translation units and only a screen that names them links.
if ($Regex) {
    $runtime += @('dil_regex_parse', 'dil_regex_run') | ForEach-Object { Join-Path $root "dil\runtime\$_.cpp" }
}
if ($Style -eq 'material2') {
    $runtime += @('dil_glow', 'dil_material') | ForEach-Object { Join-Path $root "dil\runtime\$_.cpp" }
}
# dil::json: what a persisted list, struct or enum is kept as.
$runtime += @(Join-Path $root 'dil\json\dil_json.cpp')
$render = Get-ChildItem (Join-Path $root 'dil\render') -Filter '*.cpp' | ForEach-Object { $_.FullName }
$support = @(Join-Path $root 'dil\support\dil_desktop.cpp')

$gens = @($gens | Where-Object { $own -notcontains $_ })
$srcs = @((Join-Path $here "$Name.cpp")) + $own + $gens + $runtime + $render + $support
$def  = '/DDIL_STYLE_' + $Style.ToUpper()

$cl = "cl /nologo /std:c++17 /EHsc /W4 /O2 /utf-8 /D_CRT_SECURE_NO_WARNINGS $def /I$root /I$gen " +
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
