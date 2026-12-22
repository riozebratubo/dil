<#
.SYNOPSIS
    compile-checks the .qry runtime (dil\sql\dil_sql_qry.cpp)
    and a generated file that uses the new descriptors with the NDK's clang for
    arm64 Android, -fsyntax-only. Nothing is linked or run.

.EXAMPLE
    .\tests\qry-legacy\ndk-check.ps1
#>
[CmdletBinding()]
param()

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
Set-Location $root
$gen = Join-Path $root 'build\qry-legacy-test\gen'
if (-not (Test-Path (Join-Path $gen 'qry_legacy.qry.cpp'))) { throw 'run legacy-dtest.ps1 first (it writes gen\qry_legacy.qry.cpp)' }

$sdk = if ($env:ANDROID_SDK_ROOT) { $env:ANDROID_SDK_ROOT } elseif ($env:ANDROID_HOME) { $env:ANDROID_HOME } else { Join-Path $env:LOCALAPPDATA 'Android\Sdk' }
$ndk = Get-ChildItem (Join-Path $sdk 'ndk') -Directory | Sort-Object { [version]$_.Name } | Select-Object -Last 1
$clang = Join-Path $ndk.FullName 'toolchains\llvm\prebuilt\windows-x86_64\bin\clang++.exe'

$failed = 0
foreach ($f in @('dil\sql\dil_sql_qry.cpp', (Join-Path $gen 'qry_legacy.qry.cpp'))) {
    $diag = (& $clang --target=aarch64-linux-android26 -fsyntax-only -std=c++17 -Wall -Wextra `
        "-I$root" "-I$gen" "-I$(Join-Path $root 'dil\third_party\sqlite')" $f 2>&1 | ForEach-Object { "$_" })
    if ($LASTEXITCODE) { $failed++; "FAIL $f"; $diag | Select-Object -First 30 }
    elseif ($diag) { "ok (warnings) $f"; $diag | Select-Object -First 30 }
    else { "ok $f" }
}
exit $failed
