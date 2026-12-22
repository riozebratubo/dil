# Builds and runs pacer_test.cpp: dil::FramePacer's dts add up to the time
# that passed, whatever order vsync callbacks and frames come in.
#
#   tests\runtime-pacing\pacer-test.ps1
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$work = Join-Path $root 'build\pacer-test'
New-Item -ItemType Directory -Force -Path $work | Out-Null
$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs      = & $vswhere -latest -products * -property installationPath
$vcvars  = Join-Path $vs 'VC\Auxiliary\Build\vcvars64.bat'
$exe     = Join-Path $work 'pacer_test.exe'
$src     = Join-Path $PSScriptRoot 'pacer_test.cpp'
cmd /c "`"$vcvars`" >nul && cl /nologo /std:c++17 /EHsc /W4 /WX /O2 /I$root `"$src`" /Fe`"$exe`" /Fo`"$work\\`""
if ($LASTEXITCODE -ne 0) { throw 'the test did not build' }
& $exe
exit $LASTEXITCODE
