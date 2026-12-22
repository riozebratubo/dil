# Builds and runs v6's input routing test.
#
# ported onto dil/test as input-dtest.ps1 /
# input_dtest.cpp, which runs the same 33 scenarios through dil::test's own
# runner. This script and input-test.cpp are unchanged and still build and
# pass.
#
#   tests\runtime-input\input-test.ps1 [-Quiet]
#
# Compiled with MSVC against the runtime's own sources and ImGui's core, which
# dil.cpp still calls for its frame helpers; nothing is drawn. Scratch output
# goes to build\input-test.
[CmdletBinding()]
param([switch]$Quiet)

$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$here = $PSScriptRoot
$work = Join-Path $root 'build\input-test'
New-Item -ItemType Directory -Force -Path $work | Out-Null

$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs = & $vswhere -latest -products * -property installationPath
$vcvars = Join-Path $vs 'VC\Auxiliary\Build\vcvars64.bat'

$exe   = Join-Path $work 'input-test.exe'

$runtime = Get-ChildItem (Join-Path $root 'dil\runtime') -Filter '*.cpp' |
    Where-Object { $_.Name -in @('dil.cpp', 'dil_log.cpp', 'dil_i18n.cpp', 'dil_input.cpp', 'dil_tap.cpp', 'dil_drag.cpp', 'dil_pinch.cpp',
                                 'dil_wheel.cpp', 'dil_mousearea.cpp', 'dil_drop.cpp', 'dil_screen.cpp', 'dil_flick.cpp',
                                 'dil_fling.cpp',
                                 'dil_scrollbar.cpp', 'dil_focus.cpp', 'dil_item.cpp',
                                 'dil_row.cpp', 'dil_flow.cpp', 'dil_grid.cpp', 'dil_stack.cpp') } |
    ForEach-Object { $_.FullName }

# DIL's own renderer, since v7.1: the draw list, the font atlas and the GL
# backend. None of it touches GL without a context.
$render = Get-ChildItem (Join-Path $root 'dil\render') -Filter '*.cpp' |
    ForEach-Object { $_.FullName }

$srcs = @((Join-Path $here 'input-test.cpp')) + $runtime + $render

$cl = "cl /nologo /std:c++17 /EHsc /W4 /O2 /D_CRT_SECURE_NO_WARNINGS /I$root " +
      ($srcs -join ' ') + " /Fe$exe /Fo$work\ /link /INCREMENTAL:NO opengl32.lib"

$bat = Join-Path $work 'build.bat'
Set-Content -Path $bat -Encoding ASCII -Value @('@echo off', "call `"$vcvars`" >nul 2>&1", $cl)
$out = & cmd /c $bat 2>&1
if ($LASTEXITCODE -ne 0) {
    $out | ForEach-Object { "$_" }
    throw 'the test did not build'
}
# Warnings from the runtime and the test are worth seeing; ImGui's are not ours.
$ours = $out | Where-Object { "$_" -match 'warning' -and "$_" -notmatch 'third_party' }
if ($ours) { $ours | ForEach-Object { "$_" } }
if (-not $Quiet) { "built $exe" }

& $exe 2>&1 | ForEach-Object { "$_" }
exit $LASTEXITCODE
