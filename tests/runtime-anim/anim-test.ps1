# Builds and runs the animation runtime's test.
#
# ported onto dil/test as anim-dtest.ps1 /
# anim_dtest.cpp, which runs the same curve and behaviour checks through
# dil::test's own runner. This script and anim-test.cpp are unchanged and
# still build and pass.
#
#   tests\runtime-anim\anim-test.ps1 [-Quiet]
#
# Scratch output goes to build\anim-test.
[CmdletBinding()]
param([switch]$Quiet)

$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$here = $PSScriptRoot
$work = Join-Path $root 'build\anim-test'
New-Item -ItemType Directory -Force -Path $work | Out-Null

$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs = & $vswhere -latest -products * -property installationPath
$vcvars = Join-Path $vs 'VC\Auxiliary\Build\vcvars64.bat'

$exe  = Join-Path $work 'anim-test.exe'
$srcs = @((Join-Path $here 'anim-test.cpp'), (Join-Path $root 'dil\runtime\dil_anim.cpp'),
          (Join-Path $root 'dil\runtime\dil_easing.cpp'))
# dil_anim.h brings the animation elements in with it; the test links none of them.

$cl = "cl /nologo /std:c++17 /EHsc /W4 /WX /O2 /D_CRT_SECURE_NO_WARNINGS /I$root " +
      ($srcs -join ' ') + " /Fe$exe /Fo$work\ /link /INCREMENTAL:NO"

$bat = Join-Path $work 'build.bat'
Set-Content -Path $bat -Encoding ASCII -Value @('@echo off', "call `"$vcvars`" >nul 2>&1", $cl)
$out = & cmd /c $bat 2>&1
if ($LASTEXITCODE -ne 0) {
    $out | ForEach-Object { "$_" }
    throw 'the test did not build'
}
if (-not $Quiet) { $out | ForEach-Object { "$_" } }

& $exe 2>&1 | ForEach-Object { "$_" }
exit $LASTEXITCODE
