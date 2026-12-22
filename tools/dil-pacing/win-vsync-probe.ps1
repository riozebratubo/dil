# Builds and runs win_vsync_probe.cpp in each mode: how often the Windows
# host's animation clock disagrees with the refresh a frame was shown on.
#
#   tools\dil-pacing\win-vsync-probe.ps1 [-Frames 600] [-Modes host,wall,waitable,stats]
param([int]$Frames = 600, [string[]]$Modes = @('host', 'wall', 'waitable', 'stats'))
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$work = Join-Path $root 'build\win-vsync-probe'
New-Item -ItemType Directory -Force -Path $work | Out-Null
$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs      = & $vswhere -latest -products * -property installationPath
$vcvars  = Join-Path $vs 'VC\Auxiliary\Build\vcvars64.bat'
$exe     = Join-Path $work 'win_vsync_probe.exe'
$src     = Join-Path $PSScriptRoot 'win_vsync_probe.cpp'
cmd /c "`"$vcvars`" >nul && cl /nologo /std:c++17 /EHsc /W3 /O2 /I$root `"$src`" /Fe`"$exe`" /Fo`"$work\\`""
if ($LASTEXITCODE -ne 0) { throw 'the probe did not build' }
foreach ($m in $Modes) { & $exe --frames $Frames --mode $m }
