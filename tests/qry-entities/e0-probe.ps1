<#
.SYNOPSIS
    Builds e0_probe.cpp with MSVC and syntax-checks it with
    the NDK's clang. Both must accept it (every fact is a static_assert).
#>
[CmdletBinding()]
param()
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$here = $PSScriptRoot
$work = Join-Path $root 'build\qry-entities-e0'
New-Item -ItemType Directory -Force -Path $work | Out-Null

$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs      = & $vswhere -latest -products * -property installationPath
$vcvars  = Join-Path $vs 'VC\Auxiliary\Build\vcvars64.bat'
$exe = Join-Path $work 'e0_probe.exe'
$sqliteDir = Join-Path $root 'dil\third_party\sqlite'
$cl = "cl /nologo /std:c++17 /EHsc /W4 /utf-8 /I$root /I$sqliteDir $here\e0_probe.cpp /Fe$exe /Fo$work\ /link /INCREMENTAL:NO"
$bat = Join-Path $work 'build.bat'
Set-Content -Path $bat -Encoding ASCII -Value @('@echo off', "call `"$vcvars`" >nul 2>&1", $cl)
$out = & cmd /c $bat 2>&1
if ($LASTEXITCODE -ne 0) { $out | ForEach-Object { "$_" }; throw 'MSVC rejected the probe' }
& $exe

$sdk = if ($env:ANDROID_SDK_ROOT) { $env:ANDROID_SDK_ROOT } elseif ($env:ANDROID_HOME) { $env:ANDROID_HOME } else { Join-Path $env:LOCALAPPDATA 'Android\Sdk' }
$ndk = Get-ChildItem (Join-Path $sdk 'ndk') -Directory | Sort-Object { [version]$_.Name } | Select-Object -Last 1
$clang = Join-Path $ndk.FullName 'toolchains\llvm\prebuilt\windows-x86_64\bin\clang++.exe'
$diag = (& $clang --target=aarch64-linux-android26 -fsyntax-only -std=c++17 -Wall -Wextra "-I$root" "-I$sqliteDir" "$here\e0_probe.cpp" 2>&1 | Out-String).Trim()
if ($LASTEXITCODE) { $diag; throw 'NDK clang rejected the probe' }
if ($diag) { $diag }
'NDK clang: ok'
