<#
.SYNOPSIS
    Builds and runs dib_test.cpp: dil\platform\dil_clipboard_win32.cpp's DIB
    reader (CF_DIB / CF_DIBV5 into RGBA) on DIBs made in memory -- colour
    tables, BI_BITFIELDS masks, headers that lie. Unlike clip_win_test.ps1 it
    never touches the clipboard, so dil-test.ps1 runs it. Windows only.
    Output in build\clip-dib-test.
#>
[CmdletBinding()]
param([switch] $Quiet)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent (Split-Path -Parent (Split-Path -Parent $PSScriptRoot))
$work = Join-Path $root 'build\clip-dib-test'
New-Item -ItemType Directory -Force -Path $work | Out-Null
$vs = & "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe" -latest -property installationPath
$vcvars = Join-Path $vs 'VC\Auxiliary\Build\vcvars64.bat'
$exe = Join-Path $work 'dib_test.exe'
$cl = "cl /nologo /std:c++17 /EHsc /W4 /utf-8 /D_CRT_SECURE_NO_WARNINGS /I$root " +
      (Join-Path $PSScriptRoot 'dib_test.cpp') + " /Fe$exe /Fo$work\ /link user32.lib shell32.lib"
$bat = Join-Path $work 'build.bat'
Set-Content -Path $bat -Encoding ASCII -Value @('@echo off', "call `"$vcvars`" >nul 2>&1", $cl)
$out = & cmd /c $bat 2>&1
if ($LASTEXITCODE -ne 0) { $out | ForEach-Object { "$_" }; throw 'did not build' }
if (-not $Quiet) { $out | Where-Object { "$_" -match 'warning' } | ForEach-Object { "$_" } }
& $exe
exit $LASTEXITCODE
