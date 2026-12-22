<#
.SYNOPSIS
    Builds and runs engine-test.cpp: samples/calculator's expression engine and
    key machine, on the desktop (MSVC).

.EXAMPLE
    .\tests\apps-calculator\engine-test.ps1
#>
$ErrorActionPreference = 'Stop'
$here = $PSScriptRoot
$root = (Resolve-Path (Join-Path $here '..\..')).Path
$work = Join-Path $root 'build\calculator-engine-test'
New-Item -ItemType Directory -Force $work | Out-Null

$vs     = & "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -property installationPath
$vcvars = Join-Path $vs 'VC\Auxiliary\Build\vcvars64.bat'
$exe    = Join-Path $work 'engine-test.exe'
$bat = @('@echo off', "call `"$vcvars`" >nul 2>&1",
         "cl /nologo /std:c++17 /EHsc /O2 /W4 /utf-8 /DNOMINMAX /I`"$root`" /I`"$root\samples\calculator`" /Fo`"$work\\`" `"$here\engine-test.cpp`" /Fe`"$exe`"")
Set-Content -Path (Join-Path $work 'build.bat') -Value $bat -Encoding ASCII
$out = cmd /c (Join-Path $work 'build.bat') 2>&1
if ($LASTEXITCODE) { $out | Where-Object { "$_" -match 'error|warning' } | Select-Object -First 30; throw 'engine-test did not build' }
$out | Where-Object { "$_" -match 'warning' } | Select-Object -First 20
& $exe
exit $LASTEXITCODE
