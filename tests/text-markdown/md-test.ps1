<#
.SYNOPSIS
    Builds and runs md-test.cpp: Text.MarkdownText's converter
    (dil/runtime/dil_rich_md.cpp) and the rich-text parser's links and relative
    sizes (dil_rich_parse.cpp). MSVC, desktop; no DIL runtime.

.EXAMPLE
    .\tests\text-markdown\md-test.ps1
#>
$ErrorActionPreference = 'Stop'
$here = $PSScriptRoot
$root = (Resolve-Path (Join-Path $here '..\..')).Path
$work = Join-Path $root 'build\dil-md-test'
New-Item -ItemType Directory -Force $work | Out-Null

$vs     = & "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -property installationPath
$vcvars = Join-Path $vs 'VC\Auxiliary\Build\vcvars64.bat'
$srcs   = @("$here\md-test.cpp", "$root\dil\runtime\dil_rich_md.cpp", "$root\dil\runtime\dil_rich_parse.cpp") |
          ForEach-Object { "`"$_`"" }
$exe    = Join-Path $work 'md-test.exe'
$bat = @('@echo off', "call `"$vcvars`" >nul 2>&1",
         "cl /nologo /std:c++17 /EHsc /O2 /W4 /utf-8 /I`"$root`" /Fo`"$work\\`" $($srcs -join ' ') /Fe`"$exe`"")
Set-Content -Path (Join-Path $work 'build.bat') -Value $bat -Encoding ASCII
$out = cmd /c (Join-Path $work 'build.bat') 2>&1
if ($LASTEXITCODE) { $out | Where-Object { "$_" -match 'error|warning' } | Select-Object -First 30; throw 'md-test did not build' }
$out | Where-Object { "$_" -match 'warning' } | Select-Object -First 20
& $exe
exit $LASTEXITCODE
