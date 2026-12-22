<#
.SYNOPSIS
    Builds the dilc of git HEAD (from a `git archive`
    copy in build\nav-old, the working tree untouched) for byte-identical.py.
#>
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs      = & $vswhere -latest -products * -property installationPath
$cmake   = Join-Path $vs 'Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe'
$src = Join-Path $root 'build\nav-old\dil\compiler'
$bld = Join-Path $root 'build\nav-old\build'
$ErrorActionPreference = 'Continue'
$o = @(& $cmake -S $src -B $bld -A x64 2>&1)
if ($LASTEXITCODE -ne 0) { $o | Select-Object -Last 20; exit 1 }
$o = @(& $cmake --build $bld --config Release --parallel -- /nologo /verbosity:minimal 2>&1)
if ($LASTEXITCODE -ne 0) { $o | Where-Object { "$_" -match 'error' } | Select-Object -First 20; exit 1 }
Get-ChildItem $bld -Recurse -Filter dilc.exe | Select-Object -First 1 -ExpandProperty FullName
