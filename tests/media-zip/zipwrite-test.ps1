<#
.SYNOPSIS
    Builds and runs zipwrite-test.cpp: dil::zip::Writer's archives read back
    by dil::zip::Archive, then by Python's zipfile (second-opinion.py). MSVC,
    desktop.

.EXAMPLE
    .\tests\media-zip\zipwrite-test.ps1
#>
$ErrorActionPreference = 'Stop'
$here = $PSScriptRoot
$root = (Resolve-Path (Join-Path $here '..\..')).Path
$work = Join-Path $root 'build\dil-zipwrite-test'
New-Item -ItemType Directory -Force $work | Out-Null

$vs     = & "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -property installationPath
$vcvars = Join-Path $vs 'VC\Auxiliary\Build\vcvars64.bat'
$srcs   = @("$here\zipwrite-test.cpp",
            "$root\dil\zip\dil_zip_writer.cpp", "$root\dil\zip\dil_zip.cpp",
            "$root\dil\runtime\dil_deflate.cpp", "$root\dil\runtime\dil_inflate.cpp") | ForEach-Object { "`"$_`"" }
$exe    = Join-Path $work 'zipwrite-test.exe'
$bat = @('@echo off', "call `"$vcvars`" >nul 2>&1",
         "cl /nologo /std:c++17 /EHsc /O2 /W4 /utf-8 /DNOMINMAX /I`"$root`" /Fo`"$work\\`" $($srcs -join ' ') /Fe`"$exe`"")
Set-Content -Path (Join-Path $work 'build.bat') -Value $bat -Encoding ASCII
$out = cmd /c (Join-Path $work 'build.bat') 2>&1
if ($LASTEXITCODE) { $out | Where-Object { "$_" -match 'error|warning' } | Select-Object -First 30; throw 'zipwrite-test did not build' }
$out | Where-Object { "$_" -match 'warning' } | Select-Object -First 20
Push-Location $work
try {
    & $exe
    if ($LASTEXITCODE) { exit $LASTEXITCODE }
    python (Join-Path $here 'second-opinion.py')
    exit $LASTEXITCODE
} finally { Pop-Location }
