<#
.SYNOPSIS
    Builds and runs clipboard_win_probe.cpp -- the Windows half
    of the rich clipboard (dil/platform/dil_clipboard_win32.cpp) against the
    real clipboard. It replaces the clipboard's content, so it skips itself
    unless that is plain text or nothing, and puts the text back.

.EXAMPLE
    .\tests\controls-links\clipboard-win-probe.ps1
#>
[CmdletBinding()]
param()

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$here = $PSScriptRoot
$work = Join-Path $root 'build\dil-links-clip'
New-Item -ItemType Directory -Force -Path $work | Out-Null

$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs      = & $vswhere -latest -products * -property installationPath
$vcvars  = Join-Path $vs 'VC\Auxiliary\Build\vcvars64.bat'
$exe     = Join-Path $work 'clipboard-win-probe.exe'

$srcs = @((Join-Path $here 'clipboard_win_probe.cpp'),
          (Join-Path $root 'dil\platform\dil_clipboard_win32.cpp'),
          (Join-Path $root 'dil\runtime\dil_png_write.cpp'),
          (Join-Path $root 'dil\runtime\dil_jpeg_write.cpp'),
          (Join-Path $root 'dil\runtime\dil_deflate.cpp'))
$cl = "cl /nologo /std:c++17 /EHsc /W3 /O2 /utf-8 /D_CRT_SECURE_NO_WARNINGS /I$root " +
      ($srcs -join ' ') + " /Fe$exe /Fo$work\ /link /INCREMENTAL:NO user32.lib shell32.lib"
$bat = Join-Path $work 'build.bat'
Set-Content -Path $bat -Encoding ASCII -Value @('@echo off', "call `"$vcvars`" >nul 2>&1", $cl)
$out = & cmd /c $bat 2>&1
if ($LASTEXITCODE -ne 0) {
    $out | Where-Object { "$_" -match 'error' } | Select-Object -First 20 | ForEach-Object { "$_" }
    throw 'the probe did not build'
}
& $exe
exit $LASTEXITCODE
