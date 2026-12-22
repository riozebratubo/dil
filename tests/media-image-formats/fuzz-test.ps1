<#
.SYNOPSIS
    Mutation-fuzzes the WebP decoder, the GIF reader and the HEIF container
    parser under AddressSanitizer.

.DESCRIPTION
    Seeds are the files webp-test.ps1, gif-stream-test.ps1, avif-test.ps1 and
    heic-test.ps1 made (run those first). Each seed is mutated -Iterations
    times. A memory error stops the run with ASan's report; otherwise it prints
    how many mutants decoded and how many were refused. Scratch output in
    build\fuzz-test.

.EXAMPLE
    .\tests\media-image-formats\fuzz-test.ps1 -Iterations 3000
#>
[CmdletBinding()]
param([int] $Iterations = 2000)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$here = $PSScriptRoot
$work = Join-Path $root 'build\fuzz-test'
New-Item -ItemType Directory -Force -Path $work | Out-Null

$seeds = @()
foreach ($d in 'webp-test', 'gif-stream-test', 'avif-test', 'heic-test') {
    $dir = Join-Path $root "build\$d"
    if (Test-Path $dir) {
        $seeds += Get-ChildItem $dir -File | Where-Object { $_.Extension -in '.webp', '.gif', '.avif', '.heic' -and $_.Length -lt 300000 } |
            ForEach-Object { $_.FullName }
    }
}
if (-not $seeds) { throw 'no seeds: run webp-test.ps1, gif-stream-test.ps1, avif-test.ps1 and heic-test.ps1 first' }

$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs = & $vswhere -latest -products * -property installationPath
$vcvars = Join-Path $vs 'VC\Auxiliary\Build\vcvars64.bat'
$exe  = Join-Path $work 'fuzz-test.exe'
$srcs = @((Join-Path $here 'fuzz-test.cpp'), (Join-Path $root 'dil\runtime\dil_webp.cpp'),
          (Join-Path $root 'dil\runtime\dil_gif.cpp'), (Join-Path $root 'dil\runtime\dil_heif.cpp'))
$cl = "cl /nologo /std:c++17 /EHsc /W4 /O1 /Zi /fsanitize=address /D_CRT_SECURE_NO_WARNINGS /I$root " +
      ($srcs -join ' ') + " /Fe$exe /Fo$work\ /link /INCREMENTAL:NO"
$bat = Join-Path $work 'build.bat'
Set-Content -Path $bat -Encoding ASCII -Value @('@echo off', "call `"$vcvars`" >nul 2>&1", $cl)
$out = & cmd /c $bat 2>&1
if ($LASTEXITCODE -ne 0) { $out | ForEach-Object { "$_" }; throw 'the fuzzer did not build' }

# ASan's runtime DLL sits beside the compiler.
$asanDir = Split-Path (& cmd /c "call `"$vcvars`" >nul 2>&1 && where cl" | Select-Object -First 1)
$env:PATH = "$asanDir;$env:PATH"
& $exe $Iterations @seeds 2>&1 | ForEach-Object { "$_" }
exit $LASTEXITCODE
