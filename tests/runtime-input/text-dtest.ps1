# Builds and runs text_dtest.cpp, the port of
# text-test.ps1 onto dil/test: same checks -- UTF-8, the edit buffer and its
# undo, validators, the regex matcher, TextInput/TextEdit -- now DIL_TEST
# cases with dil/test's own runner instead of one hand-rolled tally.
# text-test.ps1 stays as it was.
#
#   tests\runtime-input\text-dtest.ps1 [-Quiet]
#
# Compiled with MSVC against the runtime's own sources; loads a monospace
# system font once, in DIL_TEST_SUITE_HOOKS' init_suite, so text measures.
# Scratch output goes to build\text-dtest.
[CmdletBinding()]
param([switch]$Quiet)

$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$here = $PSScriptRoot
$work = Join-Path $root 'build\text-dtest'
New-Item -ItemType Directory -Force -Path $work | Out-Null

$exe   = Join-Path $work 'text_dtest.exe'

$runtime = Get-ChildItem (Join-Path $root 'dil\runtime') -Filter '*.cpp' |
    Where-Object { $_.Name -in @('dil.cpp', 'dil_log.cpp', 'dil_i18n.cpp', 'dil_input.cpp', 'dil_tap.cpp', 'dil_focus.cpp', 'dil_screen.cpp', 'dil_item.cpp',
                                 'dil_font.cpp', 'dil_textbuffer.cpp', 'dil_unicode.cpp', 'dil_validator.cpp',
                                 'dil_textinput.cpp', 'dil_input_mask.cpp') } |
    ForEach-Object { $_.FullName }

# DIL's own renderer, since v7.1: the draw list, the font atlas and the GL
# backend. None of it touches GL without a context.
$render = Get-ChildItem (Join-Path $root 'dil\render') -Filter '*.cpp' |
    ForEach-Object { $_.FullName }

# dil.cpp defines want_next_frame/want_frame_at/want_frame_in and
# run_frame_tasks; dil_test_host.cpp's stand-ins are not linked here -- that
# would duplicate them. dil::after's run_posted/run_due_timers are not
# dil.cpp's, and dil_test_loop.cpp's pump() references them unconditionally.
$dtest = @(
    (Join-Path $root 'dil\runtime\dil_after.cpp'),
    (Join-Path $root 'dil\test\dil_test.cpp'),
    (Join-Path $root 'dil\test\dil_test_loop.cpp'),
    (Join-Path $root 'dil\test\dil_test_main.cpp'))

$srcs = @((Join-Path $here 'text_dtest.cpp')) + $runtime + $render + $dtest

# /W3, /utf-8 as text-test.ps1 used: dil/test's own sources are only ever
# built at /W3 (dil_test.cmake's own choice), and this script compiles them
# in the same command line as the rest.
$cl = "cl /nologo /MP /std:c++17 /EHsc /W3 /O2 /utf-8 /D_CRT_SECURE_NO_WARNINGS /I$root " +
      ($srcs -join ' ') + " /Fe$exe /Fo$work\ /link /INCREMENTAL:NO opengl32.lib"

. (Join-Path $root 'tests\harness\dil-cl.ps1')   # Invoke-DilCl, Get-DilControls: the runtime's objects are shared
$out = Invoke-DilCl $cl -Work $work
if ($LASTEXITCODE -ne 0) {
    $out | ForEach-Object { "$_" }
    throw 'the test did not build'
}
$ours = $out | Where-Object { "$_" -match 'warning' -and "$_" -notmatch 'third_party' }
if ($ours) { $ours | ForEach-Object { "$_" } }
if (-not $Quiet) { "built $exe" }

& $exe 2>&1 | ForEach-Object { "$_" }
exit $LASTEXITCODE
