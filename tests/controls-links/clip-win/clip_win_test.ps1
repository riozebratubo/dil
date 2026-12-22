<#
.SYNOPSIS
    builds and runs clip_win_test.cpp against
    dil\platform\dil_clipboard_win32.cpp, on the real clipboard (whatever it
    held is replaced). Output in build\gaps3-h7-clip.
#>
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent (Split-Path -Parent (Split-Path -Parent $PSScriptRoot))
$work = Join-Path $root 'build\gaps3-h7-clip'
New-Item -ItemType Directory -Force -Path $work | Out-Null
$vs = & "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe" -latest -property installationPath
$vcvars = Join-Path $vs 'VC\Auxiliary\Build\vcvars64.bat'
$exe = Join-Path $work 'clip_win_test.exe'
$srcs = @((Join-Path $PSScriptRoot 'clip_win_test.cpp'), (Join-Path $root 'dil\platform\dil_clipboard_win32.cpp'))
$cl = "cl /nologo /std:c++17 /EHsc /W4 /utf-8 /D_CRT_SECURE_NO_WARNINGS /I$root " + ($srcs -join ' ') +
      " /Fe$exe /Fo$work\ /link user32.lib shell32.lib"
$bat = Join-Path $work 'build.bat'
Set-Content -Path $bat -Encoding ASCII -Value @('@echo off', "call `"$vcvars`" >nul 2>&1", $cl)
$out = & cmd /c $bat 2>&1
if ($LASTEXITCODE -ne 0) { $out | ForEach-Object { "$_" }; throw 'did not build' }
$out | Where-Object { "$_" -match 'warning' } | ForEach-Object { "$_" }
& $exe
