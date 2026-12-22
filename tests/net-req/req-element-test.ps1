<#
.SYNOPSIS
    Compiles tests\net-req\req_element.req and req_element.dil with dilc and
    runs the Request element test.

.DESCRIPTION
    Stage 4's counterpart to req-unit-test.ps1. That one tests the .req layer
    with no DIL in the room; this one tests the DIL element on top of it, so it
    links the real runtime and drives a generated screen frame by frame with no
    window.

    Three steps: dilc compiles the .req, dilc compiles the .dil *against* that
    .req (--requests, which is what makes `Request { request: "ok" }` a
    compile-time thing), and the C++ is built and run against
    tests\net-core\net_fake_backend.h -- the same server made of if-statements
    every other v13/v14 test uses.

.EXAMPLE
    .\tests\net-req\req-element-test.ps1

.EXAMPLE
    .\tests\net-req\req-element-test.ps1 -NoBuildDilc
#>
[CmdletBinding()]
param([switch] $Quiet, [switch] $NoBuildDilc, [string] $Style = 'material')

$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$here = $PSScriptRoot
$work = Join-Path $root 'build\req-element-test'
$gen  = Join-Path $work 'gen'
New-Item -ItemType Directory -Force -Path $gen | Out-Null

$dilc = Join-Path $root 'build\dilc-host\dilc.exe'
if (-not $NoBuildDilc) {
    & (Join-Path $here 'req-build-dilc.ps1') -Quiet:$Quiet
}
if (-not (Test-Path $dilc)) { throw "no dilc at $dilc" }

$controls = Join-Path $root 'dil\controls'
$req = Join-Path $here 'req_element.req'
$dil = Join-Path $here 'req_element.dil'

# The controls the screen's Text elements pull in, and theme.dil.
& (Join-Path $root 'tests\controls-core\gen-controls.ps1') -Dilc $dilc -Out $gen -Style $Style
$gens = @(Get-ChildItem $gen -Filter '*.dil.cpp' | ForEach-Object { $_.FullName })

& $dilc $req -o $gen
if ($LASTEXITCODE -ne 0) { throw 'dilc did not compile req_element.req' }

& $dilc $dil -o $gen --controls $controls --style $Style --requests $req
if ($LASTEXITCODE -ne 0) { throw 'dilc did not compile req_element.dil' }
if (-not $Quiet) { "dilc wrote $gen\req_element.dil.h and .cpp" }

$own  = @((Join-Path $gen 'req_element.dil.cpp'), (Join-Path $gen 'req_element.req.cpp'))
$gens = @($gens | Where-Object { $own -notcontains $_ })

$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs      = & $vswhere -latest -products * -property installationPath
$vcvars  = Join-Path $vs 'VC\Auxiliary\Build\vcvars64.bat'

$exe = Join-Path $work 'req-element-test.exe'

$runtime = @('dil', 'dil_input', 'dil_tap', 'dil_drag', 'dil_pinch', 'dil_wheel', 'dil_mousearea',
             'dil_focus', 'dil_item', 'dil_row', 'dil_flow', 'dil_grid', 'dil_stack',
             'dil_anim', 'dil_easing', 'dil_animation', 'dil_anim_group', 'dil_anim_property',
             'dil_anim_action', 'dil_anim_spring', 'dil_anim_smoothed', 'dil_behavior',
             'dil_anim_anchor', 'dil_anim_parent', 'dil_view_transition',
             'dil_textbuffer', 'dil_validator', 'dil_textinput', 'dil_input_mask', 'dil_file_dialog', 'dil_pick', 'dil_drop', 'dil_flick',
             'dil_fling', 'dil_scrollbar', 'dil_builtins', 'dil_log', 'dil_unicode', 'dil_regex', 'dil_i18n', 'dil_date', 'dil_a11y', 'dil_screen',
             'dil_settings', 'dil_window', 'dil_fontelems', 'dil_timer', 'dil_request', 'dil_model',
             'dil_loader', 'dil_created', 'dil_signal', 'dil_view', 'dil_shape', 'dil_shape_ext', 'dil_shader_effect', 'dil_effects', 'dil_perspective', 'dil_pathview', 'dil_table',
             'dil_tree', 'dil_checkgroup', 'dil_popup', 'dil_tip', 'dil_swipe', 'dil_nav',
             'dil_image', 'dil_png', 'dil_inflate', 'dil_jpeg', 'dil_gif') |
    ForEach-Object { Join-Path $root "dil\runtime\$_.cpp" }

# dil::net, the .req runtime and the json parser the mapping walks. The backend
# is the fake one in the test itself, so no dil_net_desktop.cpp and no WinHTTP.
$net = @('dil_net', 'dil_net_body', 'dil_net_cookies', 'dil_net_psl', 'dil_net_req', 'dil_net_req_json',
         'dil_net_req_dirs') |
    ForEach-Object { Join-Path $root "dil\net\$_.cpp" }
$net += (Join-Path $root 'dil\json\dil_json.cpp')
$net += (Join-Path $root 'dil\platform\dil_platform_desktop.cpp')

$render  = Get-ChildItem (Join-Path $root 'dil\render') -Filter '*.cpp' | ForEach-Object { $_.FullName }
$support = @(Join-Path $root 'dil\support\dil_desktop.cpp')

$srcs = @((Join-Path $here 'req_element_test.cpp')) + $own + $gens + $runtime + $net +
        $render + $support
$def  = '/DDIL_STYLE_' + $Style.ToUpper()

$cl = "cl /nologo /std:c++17 /EHsc /W4 /O2 /D_CRT_SECURE_NO_WARNINGS $def " +
      "/I$root /I$gen /I$here /I$root\tests\net-core " +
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
