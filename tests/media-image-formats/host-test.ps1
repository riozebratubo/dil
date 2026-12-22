<#
.SYNOPSIS
    Builds and runs one of the image-format checks: a generator writes the
    pictures and their references, cl builds the test with the decoder
    sources, and the test compares.

.DESCRIPTION
    The per-format scripts (webp-test.ps1, gif-stream-test.ps1, ...) call
    this. Scratch output goes to build\<Work>.

.EXAMPLE
    .\tests\media-image-formats\host-test.ps1 -Generator make-gifs-disposal.py `
        -Test gif-stream-test.cpp -Sources dil\runtime\dil_gif.cpp -Work gif-stream-test
#>
[CmdletBinding()]
param(
    [Parameter(Mandatory)] [string]   $Generator,
    [Parameter(Mandatory)] [string]   $Test,
    [Parameter(Mandatory)] [string[]] $Sources,
    [Parameter(Mandatory)] [string]   $Work,
    [string[]] $Includes = @(),
    [string[]] $Defines = @(),
    [string[]] $Libs = @(),
    [string]   $Python = '',
    [switch]   $Quiet
)

$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$here = $PSScriptRoot
$dir  = Join-Path $root "build\$Work"
New-Item -ItemType Directory -Force -Path $dir | Out-Null

if ($Python) {
    $made = & $Python (Join-Path $here $Generator) $dir
} else {
    $made = & py (Join-Path $here $Generator) $dir
}
if ($LASTEXITCODE -ne 0) { $made | ForEach-Object { "$_" }; throw "could not make the pictures ($Generator)" }
if (-not $Quiet) { $made | ForEach-Object { "$_" } }

$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs = & $vswhere -latest -products * -property installationPath
$vcvars = Join-Path $vs 'VC\Auxiliary\Build\vcvars64.bat'

$exe  = Join-Path $dir ([IO.Path]::GetFileNameWithoutExtension($Test) + '.exe')
$srcs = @(Join-Path $here $Test) + ($Sources | ForEach-Object { Join-Path $root $_ })
$inc  = (@($root) + ($Includes | ForEach-Object { Join-Path $root $_ })) | ForEach-Object { "/I`"$_`"" }
$defs = $Defines | ForEach-Object { "/D$_" }
$cl = "cl /nologo /std:c++17 /EHsc /W4 /WX /O2 /D_CRT_SECURE_NO_WARNINGS " + ($inc -join ' ') + ' ' +
      ($defs -join ' ') + ' ' + ($srcs -join ' ') + " /Fe$exe /Fo$dir\ /link /INCREMENTAL:NO " + ($Libs -join ' ')

$bat = Join-Path $dir 'build.bat'
Set-Content -Path $bat -Encoding ASCII -Value @('@echo off', "call `"$vcvars`" >nul 2>&1", $cl)
$out = & cmd /c $bat 2>&1
if ($LASTEXITCODE -ne 0) {
    $out | ForEach-Object { "$_" }
    throw 'the test did not build'
}
if (-not $Quiet) { "built $exe" }

& $exe $dir 2>&1 | ForEach-Object { "$_" }
exit $LASTEXITCODE
