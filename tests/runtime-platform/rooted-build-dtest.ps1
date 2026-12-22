<#
.SYNOPSIS
    Builds and runs rooted_build_dtest.cpp: a root created by the table
    `dilc --registry` writes (the desktop preview's way in) and by
    dil::rooted() (Application::run<S>()'s), built only through Component&
    -- Component::build() is not virtual since 2026-11-03.

.EXAMPLE
    .\tests\runtime-platform\rooted-build-dtest.ps1
#>
[CmdletBinding()]
param([switch] $Quiet, [string] $TestArgs = '')

$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$here = $PSScriptRoot
$work = Join-Path $root 'build\rooted-build-dtest'
$gen  = Join-Path $work 'gen'
New-Item -ItemType Directory -Force -Path $gen | Out-Null

$dilc = if ($env:DILC) { $env:DILC } else { Join-Path $root 'build\dilc\bin\dilc.exe' }
if (-not (Test-Path $dilc)) { throw "no dilc at $dilc; build first" }

$dil = Join-Path $here 'rooted-build-test.dil'
& $dilc $dil -o $gen
if ($LASTEXITCODE -ne 0) { throw 'dilc failed on rooted-build-test.dil' }
$registry = Join-Path $gen 'rooted-registry.cpp'
& $dilc --registry $registry $dil --namespace 'ui'
if ($LASTEXITCODE -ne 0) { throw 'dilc --registry failed on rooted-build-test.dil' }
# A UI of globals alone: its registry has no component, and still compiles.
$gdil = Join-Path $here 'rooted-registry-globals.dil'
& $dilc $gdil -o $gen --namespace 'uiglob'
if ($LASTEXITCODE -ne 0) { throw 'dilc failed on rooted-registry-globals.dil' }
$gregistry = Join-Path $gen 'rooted-registry-globals.cpp'
& $dilc --registry $gregistry $gdil --namespace 'uiglob'
if ($LASTEXITCODE -ne 0) { throw 'dilc --registry failed on rooted-registry-globals.dil' }
# Two files of one name in different folders: both would be <stem>.dil.h and
# dil_globals_<stem> to the registry, which says so (review 2026-11-08).
$twin = @()
foreach ($d in 'twin-a', 'twin-b') {
    $dir = Join-Path $work $d
    New-Item -ItemType Directory -Force -Path $dir | Out-Null
    Copy-Item $gdil (Join-Path $dir 'rooted-registry-globals.dil') -Force
    $twin += Join-Path $dir 'rooted-registry-globals.dil'
}
$prevEap = $ErrorActionPreference
$ErrorActionPreference = 'Continue'
$twinLog = (& $dilc --registry (Join-Path $gen 'twin-registry.cpp') $twin[0] $twin[1] 2>&1 | ForEach-Object { "$_" }) -join "`n"
$twinCode = $LASTEXITCODE
$ErrorActionPreference = $prevEap
if ($twinCode -ne 1 -or -not $twinLog.Contains('has the same name, rooted-registry-globals.dil')) {
    throw "dilc --registry took two rooted-registry-globals.dil (exit $twinCode): $twinLog"
}
$own = @((Join-Path $gen 'rooted-build-test.dil.cpp'), $registry, (Join-Path $gen 'rooted-registry-globals.dil.cpp'), $gregistry)

$exe = Join-Path $work 'rooted-build-dtest.exe'

$runtime = @('dil', 'dil_input', 'dil_tap', 'dil_drag', 'dil_pinch', 'dil_wheel', 'dil_mousearea',
             'dil_focus', 'dil_item', 'dil_row', 'dil_flow', 'dil_grid', 'dil_stack',
             'dil_anim', 'dil_easing', 'dil_animation', 'dil_anim_group', 'dil_anim_property',
             'dil_anim_action', 'dil_anim_spring', 'dil_anim_smoothed', 'dil_behavior',
             'dil_anim_anchor', 'dil_anim_parent', 'dil_view_transition',
             'dil_textbuffer', 'dil_validator', 'dil_textinput', 'dil_input_mask', 'dil_file_dialog', 'dil_pick', 'dil_drop', 'dil_flick', 'dil_fling',
             'dil_scrollbar', 'dil_builtins', 'dil_log', 'dil_unicode', 'dil_regex', 'dil_i18n', 'dil_date', 'dil_a11y', 'dil_screen', 'dil_settings', 'dil_window', 'dil_fontelems', 'dil_timer', 'dil_after', 'dil_model',
             'dil_loader', 'dil_created', 'dil_signal', 'dil_view', 'dil_shape', 'dil_shape_ext', 'dil_shader_effect', 'dil_effects', 'dil_perspective', 'dil_pathview', 'dil_table', 'dil_tree', 'dil_reflect') |
    ForEach-Object { Join-Path $root "dil\runtime\$_.cpp" }
$render  = Get-ChildItem (Join-Path $root 'dil\render') -Filter '*.cpp' | ForEach-Object { $_.FullName }
$support = @(Join-Path $root 'dil\support\dil_desktop.cpp')
$dtest   = @('dil_test', 'dil_test_loop', 'dil_test_main', 'dil_test_screen', 'dil_test_find') |
    ForEach-Object { Join-Path $root "dil\test\$_.cpp" }

$srcs = @((Join-Path $here 'rooted_build_dtest.cpp')) + $own + $runtime + $render + $support + $dtest
$def  = '/DDIL_TEST_HOOKS'

$cl = "cl /nologo /MP /std:c++17 /EHsc /W4 /O2 /D_CRT_SECURE_NO_WARNINGS $def /I$root /I$gen " +
      ($srcs -join ' ') + " /Fe$exe /Fo$work\ /link /INCREMENTAL:NO opengl32.lib user32.lib"

. (Join-Path $root 'tests\harness\dil-cl.ps1')   # Invoke-DilCl, Get-DilControls: the runtime's objects are shared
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
