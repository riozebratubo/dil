# Builds dilc on its own, into build\dilc-standalone, and prints its path.
#
#   tests\runtime-png\dilc.ps1 [-Quiet]
#
# The app's build builds dilc too, as a nested project; this is the same
# compiler without waiting for anything Android.
[CmdletBinding()]
param([switch]$Quiet)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$dir  = Join-Path $root 'build\dilc-standalone'

$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs = & $vswhere -latest -products * -property installationPath
$cmake = Join-Path $vs 'Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe'
if (-not (Test-Path $cmake)) { $cmake = 'cmake' }

if (-not (Test-Path (Join-Path $dir 'CMakeCache.txt'))) {
    & $cmake -S (Join-Path $root 'dil\compiler') -B $dir -DDILC_OUTPUT_DIR="$dir\bin" |
        ForEach-Object { if (-not $Quiet) { "$_" } }
    if ($LASTEXITCODE) { throw 'cmake configure failed' }
}

$out = & $cmake --build $dir --config Release 2>&1
$out | ForEach-Object { if (-not $Quiet -or $LASTEXITCODE) { "$_" } }
if ($LASTEXITCODE) { throw 'dilc did not build' }

"$dir\bin\dilc.exe"
