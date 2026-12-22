<#
.SYNOPSIS
    crypto-vectors.cpp for the phone: built with the NDK's clang as a plain
    arm64 executable, pushed to /data/local/tmp and run there over adb. Shows
    the ARMv8 Cryptography Extensions path, and what Argon2id at an app'
    parameters costs on a phone. -Abi armeabi-v7a runs the software AES path.

.EXAMPLE
    .\tests\runtime-crypto\crypto-vectors-android.ps1 -Serial <serial>
#>
param([string]$Serial = $env:ANDROID_SERIAL, [string]$Abi = 'arm64-v8a', [switch]$Quick)
$ErrorActionPreference = 'Stop'
$here = $PSScriptRoot
$root = (Resolve-Path (Join-Path $here '..\..')).Path
$work = Join-Path $root "build\crypto-vectors\android-$Abi"
New-Item -ItemType Directory -Force $work | Out-Null

$ndkRoot = Join-Path $env:LOCALAPPDATA 'Android\Sdk\ndk'
$ndk     = Get-ChildItem $ndkRoot -Directory | Sort-Object Name -Descending | Select-Object -First 1
$bin     = Join-Path $ndk.FullName 'toolchains\llvm\prebuilt\windows-x86_64\bin'
$target  = if ($Abi -eq 'arm64-v8a') { 'aarch64-linux-android26' } else { 'armv7a-linux-androideabi26' }
$clang   = Join-Path $bin 'clang++.exe'
$exe     = Join-Path $work 'crypto-vectors'

$srcs = @("$here\crypto-vectors.cpp",
          "$root\dil\crypto\dil_crypto_util.cpp", "$root\dil\crypto\dil_crypto_sha256.cpp", "$root\dil\crypto\dil_crypto_sha1.cpp", "$root\dil\crypto\dil_crypto_md5.cpp",
          "$root\dil\crypto\dil_crypto_blake2b.cpp", "$root\dil\crypto\dil_crypto_argon2.cpp",
          "$root\dil\crypto\dil_crypto_aes.cpp")
& $clang --target=$target -std=c++17 -O2 -Wall -Wextra -static-libstdc++ -fPIE -pie "-I$root" "-I$here" @srcs -o $exe
if ($LASTEXITCODE) { throw 'crypto-vectors did not build for Android' }

adb -s $Serial push $exe /data/local/tmp/crypto-vectors | Out-Null
$arg = if ($Quick) { '--quick' } else { '' }
adb -s $Serial shell "chmod 755 /data/local/tmp/crypto-vectors && /data/local/tmp/crypto-vectors $arg; echo exit=`$?"
