# Builds and runs v5's positioning runtime test.
#
# ported onto dil/test as layout-dtest.ps1 /
# layout_dtest.cpp, which runs the same five stages through dil::test's own
# runner. This script and layout-test.cpp are unchanged and still build and
# pass.
#
#   tests\runtime-layout\layout-test.ps1 [-Quiet]
#
# Compiled with MSVC against the runtime's own sources and DIL's renderer, which
# dil.cpp needs for a frame; nothing is drawn and no GL context is ever made, so
# the backend stays idle. Scratch output goes to build\layout-test.
[CmdletBinding()]
param([switch]$Quiet)

$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$here = $PSScriptRoot
$work = Join-Path $root 'build\layout-test'
New-Item -ItemType Directory -Force -Path $work | Out-Null

$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs = & $vswhere -latest -products * -property installationPath
$vcvars = Join-Path $vs 'VC\Auxiliary\Build\vcvars64.bat'

$exe = Join-Path $work 'layout-test.exe'

# The runtime translation units the test reaches. Each positioner is its own,
# as it is in the app, so the list grows stage by stage.
$runtime = Get-ChildItem (Join-Path $root 'dil\runtime') -Filter '*.cpp' |
    Where-Object { $_.Name -in @('dil.cpp', 'dil_log.cpp', 'dil_i18n.cpp', 'dil_input.cpp', 'dil_tap.cpp', 'dil_drag.cpp', 'dil_pinch.cpp',
                                 'dil_wheel.cpp', 'dil_mousearea.cpp', 'dil_focus.cpp', 'dil_item.cpp', 'dil_row.cpp', 'dil_flow.cpp',
                                 'dil_grid.cpp', 'dil_stack.cpp') } |
    ForEach-Object { $_.FullName }

# DIL's own renderer, since v7.1: the draw list, the font atlas and the GL
# backend. None of it touches GL without a context.
$render = Get-ChildItem (Join-Path $root 'dil\render') -Filter '*.cpp' |
    ForEach-Object { $_.FullName }

$srcs = @((Join-Path $here 'layout-test.cpp')) + $runtime + $render

$cl = "cl /nologo /std:c++17 /EHsc /W4 /O2 /D_CRT_SECURE_NO_WARNINGS /I$root " +
      ($srcs -join ' ') + " /Fe$exe /Fo$work\ /link /INCREMENTAL:NO opengl32.lib"

$bat = Join-Path $work 'build.bat'
Set-Content -Path $bat -Encoding ASCII -Value @('@echo off', "call `"$vcvars`" >nul 2>&1", $cl)
$out = & cmd /c $bat 2>&1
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
