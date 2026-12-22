<#
.SYNOPSIS
    Builds crypto-vectors.cpp with cl and with clang-cl (the target attributes
    on the AES-NI path differ between them) and runs both: dil::crypto against
    the RFC/NIST vectors and vectors.inc (make_vectors.py).

.EXAMPLE
    .\tests\runtime-crypto\crypto-vectors.ps1
    .\tests\runtime-crypto\crypto-vectors.ps1 -Quick     # skip the timings
#>
param([switch]$Quick, [switch]$Quiet)
$ErrorActionPreference = 'Stop'
$here = $PSScriptRoot
$root = (Resolve-Path (Join-Path $here '..\..')).Path
$work = Join-Path $root 'build\crypto-vectors'
New-Item -ItemType Directory -Force $work | Out-Null

$vs     = & "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -property installationPath
$vcvars = Join-Path $vs 'VC\Auxiliary\Build\vcvars64.bat'
$srcs   = @("$here\crypto-vectors.cpp",
            "$root\dil\crypto\dil_crypto_util.cpp", "$root\dil\crypto\dil_crypto_sha256.cpp", "$root\dil\crypto\dil_crypto_sha1.cpp", "$root\dil\crypto\dil_crypto_md5.cpp",
            "$root\dil\crypto\dil_crypto_blake2b.cpp", "$root\dil\crypto\dil_crypto_argon2.cpp",
            "$root\dil\crypto\dil_crypto_aes.cpp") | ForEach-Object { "`"$_`"" }

$failed = 0
foreach ($cc in @('cl', 'clang-cl')) {
    $obj = Join-Path $work $cc
    New-Item -ItemType Directory -Force $obj | Out-Null
    $exe = Join-Path $obj 'crypto-vectors.exe'
    $bat = @('@echo off', "call `"$vcvars`" >nul 2>&1",
             "$cc /nologo /std:c++17 /EHsc /O2 /W4 /utf-8 /DNOMINMAX /I`"$root`" /I`"$here`" /Fo`"$obj\\`" $($srcs -join ' ') /Fe`"$exe`"")
    Set-Content -Path (Join-Path $obj 'build.bat') -Value $bat -Encoding ASCII
    $out = cmd /c (Join-Path $obj 'build.bat') 2>&1
    if ($LASTEXITCODE) { $out | Where-Object { "$_" -match 'error|warning' } | Select-Object -First 30; throw "crypto-vectors did not build with $cc" }
    $out | Where-Object { "$_" -match 'warning' } | Select-Object -First 20
    Write-Host "== $cc"
    if ($Quick) { & $exe --quick } else { & $exe }
    if ($LASTEXITCODE) { $failed += $LASTEXITCODE }
}
exit $failed
