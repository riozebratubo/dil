<#
.SYNOPSIS
    Builds and runs dyn_dtest.cpp -- dil::dyn's registry
    (the primitives' table from `dilc --dyn-primitives`, Button opted in with
    `--dyn Button`), trees built from C++ by name, and Host, driven headless
    through dil::test::Screen.

.EXAMPLE
    .\tests\runtime-dyn\dyn-test.ps1
    .\tests\runtime-dyn\dyn-test.ps1 -NoBuildDilc
#>
[CmdletBinding()]
param([switch] $Quiet, [switch] $NoBuildDilc, [switch] $DebugBuild, [string] $Style = 'material', [string] $TestArgs = '')

$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$here = $PSScriptRoot
$work = Join-Path $root 'build\dil-v12-dyn'
$gen  = Join-Path $work 'gen'
New-Item -ItemType Directory -Force -Path $gen | Out-Null

$dilc = Join-Path $root 'build\dilc-host\dilc.exe'
if (-not $NoBuildDilc) {
    & (Join-Path $root 'tests\net-req\req-build-dilc.ps1') -Quiet:$Quiet
}
if (-not (Test-Path $dilc)) { throw "no dilc at $dilc" }

$controls = Join-Path $root 'dil\controls'
. (Join-Path $root 'tests\harness\dil-cl.ps1')   # Invoke-DilCl, Get-DilControls: the runtime's objects are shared

# The controls are generated once per style into build\dt-objs, for every suite; a copy an

# older run generated here would shadow them on /I$gen.

$ctlGen = Get-DilControls -Dilc $dilc -Style $Style -Extra @('--dyn', 'Button')
Clear-DilControlsCopy -Gen $gen -Controls $ctlGen

& $dilc --dyn-primitives (Join-Path $gen 'dil_dyn_primitives.cpp')
if ($LASTEXITCODE -ne 0) { throw 'dilc --dyn-primitives failed' }
$dil = Join-Path $here 'dyn_screen.dil'
& $dilc $dil -o $gen --controls $controls --style $Style --module dynamic
if ($LASTEXITCODE -ne 0) { throw 'dilc did not compile dyn_screen.dil' }

$own  = @(Join-Path $gen 'dyn_screen.dil.cpp')
$gens = @(Get-ChildItem $ctlGen -Filter '*.cpp' | ForEach-Object { $_.FullName }) +
        @(Get-ChildItem $gen -Filter '*.cpp' | ForEach-Object { $_.FullName } | Where-Object { $own -notcontains $_ })

$exe = Join-Path $work 'dyn-test.exe'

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
$dynsrc  = @('dil\dyn\dil_dyn.cpp', 'dil\dyn\dil_dyn_doc.cpp', 'dil\dyn\dil_dyn_sign.cpp', 'dil\json\dil_json.cpp',
             # fetch(), over a backend that is not a network (dyn_net_fake.cpp)
             'dil\dyn\dil_dyn_net.cpp', 'dil\net\dil_net.cpp', 'dil\net\dil_net_client.cpp',
             'dil\net\dil_net_body.cpp', 'dil\net\dil_net_cookies.cpp', 'dil\net\dil_net_psl.cpp',
             'dil\net\dil_net_status.cpp', 'tests\runtime-dyn\dyn_net_fake.cpp') |
    ForEach-Object { Join-Path $root $_ }
$plat    = @(Join-Path $root 'dil\platform\dil_platform_desktop.cpp')
$render  = Get-ChildItem (Join-Path $root 'dil\render') -Filter '*.cpp' | ForEach-Object { $_.FullName }
$support = @(Join-Path $root 'dil\support\dil_desktop.cpp')
$dtest   = @('dil_test', 'dil_test_loop', 'dil_test_screen', 'dil_test_find') |
    ForEach-Object { Join-Path $root "dil\test\$_.cpp" }

$srcs = @((Join-Path $here 'dyn_dtest.cpp')) + $own + $gens + $runtime + $dynsrc + $plat + $render + $support + $dtest
$def  = '/DDIL_STYLE_' + $Style.ToUpper() + ' /DDIL_TEST_HOOKS'

# -DebugBuild: symbols for cdb, and the debug CRT's checked iterators and heap.
$opt = if ($DebugBuild) { "/Zi /Od /MTd /D_DEBUG /Fd$work\dyn-test.pdb" } else { "/O2" }
$dbg = if ($DebugBuild) { " /DEBUG" } else { "" }
$cl = "cl /nologo /std:c++17 /EHsc /W3 $opt /utf-8 /D_CRT_SECURE_NO_WARNINGS $def " +
      "/I$root /I$gen /I$ctlGen /I$here " +
      ($srcs -join ' ') + " /Fe$exe /Fo$work\ /link /INCREMENTAL:NO$dbg opengl32.lib user32.lib"

$out = Invoke-DilCl $cl -Work $work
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
