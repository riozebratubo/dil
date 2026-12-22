<#
.SYNOPSIS
    Checks DIL's regular expressions, compiled and interpreted, against node's
    answers for tests\text-strings\regex_corpus.jsonl.

.DESCRIPTION
    1. node regex_expected.js writes regex_cases.txt and regex_expected.h.
    2. regex_gen (dilc's own dil_regex_cxx.cpp and the parser) compiles every
       pattern into regex_compiled_gen.h.
    3. regex_test.cpp is built against dil_regex*.cpp and dil_unicode.cpp and
       run. Everything lands in build\dil-strings; nothing is deleted.

.EXAMPLE
    .\tests\text-strings\regex-test.ps1
#>
[CmdletBinding()]
param(
    # What tests\dil-test.ps1 passes every script suite; this one prints
    # little anyway.
    [switch] $Quiet
)

$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$here = $PSScriptRoot
$work = Join-Path $root 'build\dil-strings'
New-Item -ItemType Directory -Force -Path $work | Out-Null

& node (Join-Path $here 'regex_expected.js') $work
if ($LASTEXITCODE -ne 0) { throw 'regex_expected.js failed' }

$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs = & $vswhere -latest -products * -property installationPath
$vcvars = Join-Path $vs 'VC\Auxiliary\Build\vcvars64.bat'

function Build([string] $name, [string[]] $srcs) {
    $exe = Join-Path $work "$name.exe"
    $obj = Join-Path $work "obj-$name"
    New-Item -ItemType Directory -Force -Path $obj | Out-Null
    $cl = "cl /nologo /std:c++17 /EHsc /W4 /O2 /utf-8 /D_CRT_SECURE_NO_WARNINGS /I$root /I$work " +
          ($srcs -join ' ') + " /Fe$exe /Fo$obj\ /link /INCREMENTAL:NO"
    $bat = Join-Path $work "build-$name.bat"
    Set-Content -Path $bat -Encoding ASCII -Value @('@echo off', "call `"$vcvars`" >nul 2>&1", $cl)
    $out = & cmd /c $bat 2>&1
    if ($LASTEXITCODE -ne 0) {
        $out | ForEach-Object { "$_" }
        throw "$name did not build"
    }
    $out | Where-Object { "$_" -match 'warning' } | ForEach-Object { "$_" }
    return $exe
}

$gen = Build 'regex_gen' @((Join-Path $here 'regex_gen.cpp'),
                          (Join-Path $root 'dil\compiler\dil_regex_cxx.cpp'),
                          (Join-Path $root 'dil\runtime\dil_regex_parse.cpp'),
                          (Join-Path $root 'dil\runtime\dil_regex_props.cpp'),
                          (Join-Path $root 'dil\runtime\dil_unicode.cpp'))
& $gen (Join-Path $work 'regex_cases.txt') (Join-Path $work 'regex_compiled_gen.h')
if ($LASTEXITCODE -ne 0) { throw 'regex_gen failed' }

$test = Build 'regex_test' @((Join-Path $here 'regex_test.cpp'),
                            (Join-Path $root 'dil\runtime\dil_regex.cpp'),
                            (Join-Path $root 'dil\runtime\dil_regex_run.cpp'),
                            (Join-Path $root 'dil\runtime\dil_regex_parse.cpp'),
                            (Join-Path $root 'dil\runtime\dil_regex_props.cpp'),
                            (Join-Path $root 'dil\runtime\dil_unicode.cpp'))
& $test
if ($LASTEXITCODE -ne 0) { throw 'regex_test failed' }
