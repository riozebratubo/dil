# Builds and runs the graphics work path test.
#
#   tests\lang-gfx\g1-path-test.ps1 [-Quiet]
#
# Compiled with MSVC against dil/render only: the path module, the draw list and
# the font atlas the draw list names. Nothing is drawn and no GL context is ever
# made. Scratch output goes to build\gfx-g1-path-test.
[CmdletBinding()]
param([switch]$Quiet)

$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$here = $PSScriptRoot
$work = Join-Path $root 'build\gfx-g1-path-test'
New-Item -ItemType Directory -Force -Path $work | Out-Null

$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs = & $vswhere -latest -products * -property installationPath
$vcvars = Join-Path $vs 'VC\Auxiliary\Build\vcvars64.bat'

$exe = Join-Path $work 'g1-path-test.exe'

$render = Get-ChildItem (Join-Path $root 'dil\render') -Filter '*.cpp' |
    ForEach-Object { $_.FullName }

# dil_gl.cpp reports through dil::log.
$srcs = @((Join-Path $here 'g1-path-test.cpp'), (Join-Path $root 'dil\runtime\dil_log.cpp')) + $render

$cl = "cl /nologo /std:c++17 /EHsc /W4 /O2 /D_CRT_SECURE_NO_WARNINGS /I$root " +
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
