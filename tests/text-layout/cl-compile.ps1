<#
.SYNOPSIS
    Compiles source files with MSVC (vcvars64) into build\dil-text\obj, for
    syntax-checking the text engine and HarfBuzz outside a full app build.

.EXAMPLE
    .\tests\text-layout\cl-compile.ps1 dil\third_party\harfbuzz\dil_harfbuzz.cc -Extra '/Idil\third_party\harfbuzz'
#>
[CmdletBinding()]
param([Parameter(Mandatory, ValueFromRemainingArguments)] [string[]] $Files, [string] $Extra = '')

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$work = Join-Path $root 'build\dil-text\obj'
New-Item -ItemType Directory -Force -Path $work | Out-Null
$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs = & $vswhere -latest -products * -property installationPath
$vcvars = Join-Path $vs 'VC\Auxiliary\Build\vcvars64.bat'
$srcs = ($Files | ForEach-Object { Join-Path $root $_ }) -join ' '
$cl = "cl /nologo /c /std:c++17 /EHsc /W3 /utf-8 /O1 /D_CRT_SECURE_NO_WARNINGS /I$root $Extra $srcs /Fo$work\"
$bat = Join-Path $work 'compile.bat'
Set-Content -Path $bat -Encoding ASCII -Value @('@echo off', "call `"$vcvars`" >nul 2>&1", $cl)
$sw = [Diagnostics.Stopwatch]::StartNew()
$out = & cmd /c $bat 2>&1
"{0:n1}s exit {1}" -f $sw.Elapsed.TotalSeconds, $LASTEXITCODE
$out | Where-Object { "$_" -match 'error|warning' } | Select-Object -First 40 | ForEach-Object { "$_" }
exit $LASTEXITCODE
