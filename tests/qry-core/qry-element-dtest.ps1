<#
.SYNOPSIS
    Compiles tests\qry-core\qry_element.qry and qry_element.dil
    with dilc, and runs the Query element test.

.DESCRIPTION
    The counterpart of req-element-dtest.ps1. qry-async-dtest.ps1 tests the
    threads and models with no DIL in the room; this tests the DIL element on top
    of them, so it links the real runtime and drives a generated screen frame by
    frame with no window.

    Three steps: dilc compiles the .qry, dilc compiles the .dil *against* that
    .qry (--queries, which is what makes `Query { query: "allNotes" }` a
    compile-time thing), and the C++ is built and run against a real SQLite file.

.EXAMPLE
    .\tests\qry-core\qry-element-dtest.ps1
    .\tests\qry-core\qry-element-dtest.ps1 -NoBuildDilc -TestArgs '-repeat 5 -shuffle'
#>
[CmdletBinding()]
param([switch] $Quiet, [switch] $NoBuildDilc, [string] $Style = 'material', [string] $TestArgs = '', [string] $DilcExe = '', [string] $WorkDir = '')

$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$here = $PSScriptRoot
$work = if ($WorkDir) { $WorkDir } else { Join-Path $root 'build\qry-element-test' }
$gen  = Join-Path $work 'gen'
New-Item -ItemType Directory -Force -Path $gen | Out-Null

$dilc = if ($DilcExe) { $DilcExe } else { Join-Path $root 'build\dilc-host\dilc.exe' }
if (-not $NoBuildDilc -and -not $DilcExe) {
    & (Join-Path $root 'tests\net-req\req-build-dilc.ps1') -Quiet:$Quiet
}
if (-not $DilcExe -and -not (Test-Path $dilc)) { throw "no dilc at $dilc" }

$controls = Join-Path $root 'dil\controls'
$qry = Join-Path $here 'qry_element.qry'
$dil = Join-Path $here 'qry_element.dil'

& (Join-Path $root 'tests\controls-core\gen-controls.ps1') -Dilc $dilc -Out $gen -Style $Style
$gens = @(Get-ChildItem $gen -Filter '*.dil.cpp' | ForEach-Object { $_.FullName })

& $dilc $qry -o $gen
if ($LASTEXITCODE -ne 0) { throw 'dilc did not compile qry_element.qry' }

& $dilc $dil -o $gen --controls $controls --style $Style --queries $qry
if ($LASTEXITCODE -ne 0) { throw 'dilc did not compile qry_element.dil' }
if (-not $Quiet) { "dilc wrote $gen\qry_element.dil.h and .cpp" }

$own  = @((Join-Path $gen 'qry_element.dil.cpp'), (Join-Path $gen 'qry_element.qry.cpp'))
$gens = @($gens | Where-Object { $own -notcontains $_ })

$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs      = & $vswhere -latest -products * -property installationPath
$vcvars  = Join-Path $vs 'VC\Auxiliary\Build\vcvars64.bat'

$exe = Join-Path $work 'qry-element-dtest.exe'

$runtime = @('dil', 'dil_input', 'dil_tap', 'dil_drag', 'dil_pinch', 'dil_wheel', 'dil_mousearea',
             'dil_focus', 'dil_item', 'dil_row', 'dil_flow', 'dil_grid', 'dil_stack',
             'dil_anim', 'dil_easing', 'dil_animation', 'dil_anim_group', 'dil_anim_property',
             'dil_anim_action', 'dil_anim_spring', 'dil_anim_smoothed', 'dil_behavior',
             'dil_anim_anchor', 'dil_anim_parent', 'dil_view_transition',
             'dil_textbuffer', 'dil_validator', 'dil_textinput', 'dil_input_mask', 'dil_file_dialog', 'dil_pick', 'dil_drop', 'dil_flick',
             'dil_fling', 'dil_scrollbar', 'dil_builtins', 'dil_log', 'dil_unicode', 'dil_regex', 'dil_i18n', 'dil_date', 'dil_a11y', 'dil_screen',
             'dil_settings', 'dil_window', 'dil_fontelems', 'dil_timer', 'dil_after', 'dil_query', 'dil_model',
             'dil_loader', 'dil_created', 'dil_signal', 'dil_view', 'dil_shape', 'dil_shape_ext', 'dil_shader_effect', 'dil_effects', 'dil_perspective', 'dil_pathview', 'dil_table',
             'dil_tree', 'dil_checkgroup', 'dil_popup', 'dil_tip', 'dil_swipe', 'dil_nav',
             'dil_image', 'dil_png', 'dil_inflate', 'dil_jpeg', 'dil_gif', 'dil_reflect') |
    ForEach-Object { Join-Path $root "dil\runtime\$_.cpp" }

# dil::sql and the runtime under a compiled .qry, with its worker.
$sql = @('dil_sql', 'dil_sql_qry', 'dil_sql_qry_async') | ForEach-Object { Join-Path $root "dil\sql\$_.cpp" }
$sqliteDir = Join-Path $root 'dil\third_party\sqlite'
$sqliteObj = Join-Path $root 'build\dilc-host\sqlite3.obj'   # req-build-dilc.ps1 made it, with the device's -D list

$render  = Get-ChildItem (Join-Path $root 'dil\render') -Filter '*.cpp' | ForEach-Object { $_.FullName }
$support = @(Join-Path $root 'dil\support\dil_desktop.cpp')
$dtest   = @('dil_test', 'dil_test_loop', 'dil_test_main', 'dil_test_screen', 'dil_test_find') |
    ForEach-Object { Join-Path $root "dil\test\$_.cpp" }

$srcs = @((Join-Path $here 'qry_element_dtest.cpp')) + $own + $gens + $runtime + $sql + $render + $support + $dtest
$def  = '/DDIL_STYLE_' + $Style.ToUpper() + ' /DDIL_TEST_HOOKS'

$cl = "cl /nologo /std:c++17 /EHsc /W4 /O2 /D_CRT_SECURE_NO_WARNINGS $def " +
      "/I$root /I$gen /I$here /I$sqliteDir " +
      ($srcs -join ' ') + " $sqliteObj /Fe$exe /Fo$work\ /link /INCREMENTAL:NO opengl32.lib user32.lib"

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

# The database files live under build\qry-element-test\ (a relative path, read
# against the repository root).
Push-Location $root
try {
    & $exe $TestArgs.Split(' ', [System.StringSplitOptions]::RemoveEmptyEntries) 2>&1 | ForEach-Object { "$_" }
    $code = $LASTEXITCODE
} finally { Pop-Location }
exit $code
