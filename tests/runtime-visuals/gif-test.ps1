<#
.SYNOPSIS
    Builds and runs the check on DIL's GIF decoder.

.DESCRIPTION
    make-gifs.py writes four GIFs with Pillow -- a still, an interlaced one, an
    animation, and one with a transparent index -- and beside each the raw RGBA
    of every frame as Pillow's own decoder composes it. GIF is lossless, so DIL
    has to match exactly, pixel for pixel.

    Scratch output goes to build\gif-test.

.EXAMPLE
    .\tests\runtime-visuals\gif-test.ps1
#>
[CmdletBinding()]
param([switch] $Quiet)

$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$here = $PSScriptRoot
$work = Join-Path $root 'build\gif-test'
New-Item -ItemType Directory -Force -Path $work | Out-Null

$made = & py (Join-Path $here 'make-gifs.py') $work
if ($LASTEXITCODE -ne 0) { $made | ForEach-Object { "$_" }; throw 'could not make the GIFs' }
if (-not $Quiet) { $made | ForEach-Object { "$_" } }

$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs = & $vswhere -latest -products * -property installationPath
$vcvars = Join-Path $vs 'VC\Auxiliary\Build\vcvars64.bat'

$exe  = Join-Path $work 'gif-test.exe'
$srcs = @((Join-Path $here 'gif-test.cpp'), (Join-Path $root 'dil\runtime\dil_gif.cpp'))
$cl = "cl /nologo /std:c++17 /EHsc /W4 /WX /O2 /D_CRT_SECURE_NO_WARNINGS /I$root " +
      ($srcs -join ' ') + " /Fe$exe /Fo$work\ /link /INCREMENTAL:NO"

$bat = Join-Path $work 'build.bat'
Set-Content -Path $bat -Encoding ASCII -Value @('@echo off', "call `"$vcvars`" >nul 2>&1", $cl)
$out = & cmd /c $bat 2>&1
if ($LASTEXITCODE -ne 0) {
    $out | ForEach-Object { "$_" }
    throw 'the test did not build'
}
if (-not $Quiet) { "built $exe" }

& $exe $work 2>&1 | ForEach-Object { "$_" }
exit $LASTEXITCODE
