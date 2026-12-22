<#
.SYNOPSIS
    Builds and runs encode-test.cpp: DIL's deflate, PNG and JPEG encoders,
    round-tripped through its own decoders (MSVC, desktop).

.EXAMPLE
    .\tests\media-encode\encode-test.ps1
#>
$ErrorActionPreference = 'Stop'
$here = $PSScriptRoot
$root = (Resolve-Path (Join-Path $here '..\..')).Path
$work = Join-Path $root 'build\dil-encode-test'
New-Item -ItemType Directory -Force $work | Out-Null

$vs     = & "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -property installationPath
$vcvars = Join-Path $vs 'VC\Auxiliary\Build\vcvars64.bat'
$srcs   = @("$here\encode-test.cpp",
            "$root\dil\runtime\dil_deflate.cpp", "$root\dil\runtime\dil_png_write.cpp",
            "$root\dil\runtime\dil_jpeg_write.cpp", "$root\dil\runtime\dil_png.cpp",
            "$root\dil\runtime\dil_jpeg.cpp", "$root\dil\runtime\dil_inflate.cpp",
            "$root\dil\runtime\dil_qr.cpp") | ForEach-Object { "`"$_`"" }
$exe    = Join-Path $work 'encode-test.exe'
$bat = @('@echo off', "call `"$vcvars`" >nul 2>&1",
         "cl /nologo /std:c++17 /EHsc /O2 /W4 /utf-8 /DNOMINMAX /I`"$root`" /Fo`"$work\\`" $($srcs -join ' ') /Fe`"$exe`"")
Set-Content -Path (Join-Path $work 'build.bat') -Value $bat -Encoding ASCII
$out = cmd /c (Join-Path $work 'build.bat') 2>&1
if ($LASTEXITCODE) { $out | Where-Object { "$_" -match 'error|warning' } | Select-Object -First 30; throw 'encode-test did not build' }
$out | Where-Object { "$_" -match 'warning' } | Select-Object -First 20
Push-Location $work
try {
    & $exe
    if ($LASTEXITCODE) { exit $LASTEXITCODE }
    python (Join-Path $here 'second-opinion.py')
    exit $LASTEXITCODE
} finally { Pop-Location }

