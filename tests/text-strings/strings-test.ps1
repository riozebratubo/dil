<#
.SYNOPSIS
    Builds and runs strings_test.cpp: DIL's string runtime and dil::uni
    against Unicode 16.0 (case_expected.txt, ucd/GraphemeBreakTest.txt).

.DESCRIPTION
    Compiles the test with dil_builtins.cpp, dil_unicode.cpp and whatever the
    test file names on its own line below, into build\dil-strings. Nothing is
    deleted afterwards.

.EXAMPLE
    .\tests\text-strings\strings-test.ps1
#>
[CmdletBinding()]
param([string] $Test = 'strings_test.cpp', [string[]] $Extra = @(), [switch] $Quiet)   # -Quiet: what dil-test.ps1 passes

$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$here = $PSScriptRoot
$work = Join-Path $root 'build\dil-strings'
New-Item -ItemType Directory -Force -Path $work | Out-Null

$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs = & $vswhere -latest -products * -property installationPath
$vcvars = Join-Path $vs 'VC\Auxiliary\Build\vcvars64.bat'

$name = [IO.Path]::GetFileNameWithoutExtension($Test)
$exe  = Join-Path $work "$name.exe"
$srcs = @((Join-Path $here $Test),
          (Join-Path $root 'dil\runtime\dil_builtins.cpp'),
          (Join-Path $root 'dil\runtime\dil_unicode.cpp'),
          (Join-Path $root 'dil\runtime\dil_builtins_collate.cpp'),
          (Join-Path $root 'dil\runtime\dil_collate.cpp'),
          (Join-Path $root 'dil\runtime\dil_collate_root.cpp'),
          (Join-Path $root 'dil\runtime\dil_i18n.cpp'),
          (Join-Path $root 'dil\runtime\dil_log.cpp')) +
        ($Extra | ForEach-Object { Join-Path $root $_ })
# to_fixed() writes NaN, the infinities and 1e21 up through dil::append(double),
# which is dil.cpp's (review 2026-11-05: the test stopped linking without it):
# dil.cpp and what it needs, as text-test.ps1 links them.
if (-not ($srcs | Where-Object { $_ -like '*\dil\runtime\dil.cpp' })) {
    $srcs += @('dil.cpp', 'dil_input.cpp', 'dil_tap.cpp', 'dil_focus.cpp', 'dil_item.cpp') |
        ForEach-Object { Join-Path $root "dil\runtime\$_" }
    $srcs += Join-Path $here 'app_stub.cpp'
    $srcs += Get-ChildItem (Join-Path $root 'dil\render') -Filter '*.cpp' | ForEach-Object { $_.FullName }
}

$cl = "cl /nologo /std:c++17 /EHsc /W4 /O2 /utf-8 /D_CRT_SECURE_NO_WARNINGS /I$root /I$work " +
      ($srcs -join ' ') + " /Fe$exe /Fo$work\ /link /INCREMENTAL:NO opengl32.lib"

$bat = Join-Path $work "build-$name.bat"
Set-Content -Path $bat -Encoding ASCII -Value @('@echo off', "call `"$vcvars`" >nul 2>&1", $cl)
$out = & cmd /c $bat 2>&1
if ($LASTEXITCODE -ne 0) {
    $out | ForEach-Object { "$_" }
    throw 'the test did not build'
}
$out | Where-Object { "$_" -match 'warning' } | ForEach-Object { "$_" }

& $exe $here
if ($LASTEXITCODE -ne 0) { throw "$name failed" }
