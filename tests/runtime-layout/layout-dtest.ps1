# Builds and runs layout_dtest.cpp, the port of
# layout-test.ps1 onto dil/test: same five stages, worked out by hand from
# the rules, now DIL_TEST cases with dil/test's own runner instead of one
# hand-rolled tally. layout-test.ps1 stays as it was.
#
#   tests\runtime-layout\layout-dtest.ps1 [-Quiet]
#
# Compiled with MSVC against the runtime's own sources and DIL's renderer, which
# dil.cpp needs for a frame; nothing is drawn and no GL context is ever made, so
# the backend stays idle. Scratch output goes to build\layout-dtest.
[CmdletBinding()]
param([switch]$Quiet)

$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$here = $PSScriptRoot
$work = Join-Path $root 'build\layout-dtest'
New-Item -ItemType Directory -Force -Path $work | Out-Null

$exe = Join-Path $work 'layout_dtest.exe'

# The runtime translation units the test reaches, exactly as layout-test.ps1
# lists them (dil.cpp defines want_next_frame/want_frame_at/want_frame_in, so
# dil_test_host.cpp's no-op stand-ins are not linked here -- that would
# duplicate them).
$runtime = Get-ChildItem (Join-Path $root 'dil\runtime') -Filter '*.cpp' |
    Where-Object { $_.Name -in @('dil.cpp', 'dil_log.cpp', 'dil_i18n.cpp', 'dil_input.cpp', 'dil_tap.cpp', 'dil_drag.cpp', 'dil_pinch.cpp',
                                 'dil_wheel.cpp', 'dil_mousearea.cpp', 'dil_focus.cpp', 'dil_item.cpp', 'dil_row.cpp', 'dil_flow.cpp',
                                 'dil_grid.cpp', 'dil_stack.cpp', 'dil_screen.cpp') } |
    ForEach-Object { $_.FullName }

# DIL's own renderer, since v7.1: the draw list, the font atlas and the GL
# backend. None of it touches GL without a context.
$render = Get-ChildItem (Join-Path $root 'dil\render') -Filter '*.cpp' |
    ForEach-Object { $_.FullName }

# dil.cpp does not define dil::after's run_posted/run_due_timers (a separate
# opt-in feature); dil_test_loop.cpp's pump() references them unconditionally.
$dtest = @(
    (Join-Path $root 'dil\runtime\dil_after.cpp'),
    (Join-Path $root 'dil\test\dil_test.cpp'),
    (Join-Path $root 'dil\test\dil_test_loop.cpp'),
    (Join-Path $root 'dil\test\dil_test_main.cpp'))

$srcs = @((Join-Path $here 'layout_dtest.cpp')) + $runtime + $render + $dtest

# /W3: dil/test's own sources are only ever built at /W3 (dil_test.cmake's own
# choice), and this script compiles them in the same command line as the rest.
$cl = "cl /nologo /MP /std:c++17 /EHsc /W3 /O2 /D_CRT_SECURE_NO_WARNINGS /I$root " +
      ($srcs -join ' ') + " /Fe$exe /Fo$work\ /link /INCREMENTAL:NO opengl32.lib"

. (Join-Path $root 'tests\harness\dil-cl.ps1')   # Invoke-DilCl, Get-DilControls: the runtime's objects are shared
$out = Invoke-DilCl $cl -Work $work
if ($LASTEXITCODE -ne 0) {
    $out | ForEach-Object { "$_" }
    throw 'the test did not build'
}
# Warnings from the runtime and the test are worth seeing; the vendored stb
# headers' are not ours.
$ours = $out | Where-Object { "$_" -match 'warning' -and "$_" -notmatch 'third_party' }
if ($ours) { $ours | ForEach-Object { "$_" } }
if (-not $Quiet) { "built $exe" }

& $exe 2>&1 | ForEach-Object { "$_" }
exit $LASTEXITCODE
