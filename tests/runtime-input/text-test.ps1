# Builds and runs v6's text editing test.
#
# ported onto dil/test as text-dtest.ps1 /
# text_dtest.cpp, which runs the same checks through dil::test's own runner.
# This script and text-test.cpp are unchanged and still build and pass.
#
#   tests\runtime-input\text-test.ps1 [-Quiet]
#
# Compiled with MSVC against the runtime's own sources and ImGui's core, whose
# default font the test measures with. Scratch output goes to build\text-test.
[CmdletBinding()]
param([switch]$Quiet)

$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$here = $PSScriptRoot
$work = Join-Path $root 'build\text-test'
New-Item -ItemType Directory -Force -Path $work | Out-Null

$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs = & $vswhere -latest -products * -property installationPath
$vcvars = Join-Path $vs 'VC\Auxiliary\Build\vcvars64.bat'

$exe   = Join-Path $work 'text-test.exe'

$runtime = Get-ChildItem (Join-Path $root 'dil\runtime') -Filter '*.cpp' |
    Where-Object { $_.Name -in @('dil.cpp', 'dil_log.cpp', 'dil_i18n.cpp', 'dil_input.cpp', 'dil_tap.cpp', 'dil_focus.cpp', 'dil_item.cpp',
                                 'dil_font.cpp', 'dil_textbuffer.cpp', 'dil_unicode.cpp', 'dil_validator.cpp',
                                 'dil_textinput.cpp', 'dil_input_mask.cpp') } |
    ForEach-Object { $_.FullName }

# DIL's own renderer, since v7.1: the draw list, the font atlas and the GL
# backend. None of it touches GL without a context.
$render = Get-ChildItem (Join-Path $root 'dil\render') -Filter '*.cpp' |
    ForEach-Object { $_.FullName }

$srcs = @((Join-Path $here 'text-test.cpp')) + $runtime + $render

$cl = "cl /nologo /std:c++17 /EHsc /W4 /O2 /utf-8 /D_CRT_SECURE_NO_WARNINGS /I$root " +
      ($srcs -join ' ') + " /Fe$exe /Fo$work\ /link /INCREMENTAL:NO opengl32.lib"

$bat = Join-Path $work 'build.bat'
Set-Content -Path $bat -Encoding ASCII -Value @('@echo off', "call `"$vcvars`" >nul 2>&1", $cl)
$out = & cmd /c $bat 2>&1
if ($LASTEXITCODE -ne 0) {
    $out | ForEach-Object { "$_" }
    throw 'the test did not build'
}
$ours = $out | Where-Object { "$_" -match 'warning' -and "$_" -notmatch 'third_party' }
if ($ours) { $ours | ForEach-Object { "$_" } }
if (-not $Quiet) { "built $exe" }

& $exe 2>&1 | ForEach-Object { "$_" }
exit $LASTEXITCODE
