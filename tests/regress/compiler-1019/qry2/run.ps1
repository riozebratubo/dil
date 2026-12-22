<#
.SYNOPSIS
    dilc review 2026-10-19, area qry2 (.qry checker + emitter): runs one probe.

.DESCRIPTION
    Compiles tests\regress\compiler-1019\qry2\<Case>.qry with
    build\dilc-host\dilc.exe into build\compiler-1019\qry2\<Case>\, prints the
    exit code and every diagnostic, then (unless -NoDump) prints the
    --dump-qry of the same file, and (with -Clang) syntax-checks the generated
    .qry.cpp with the NDK clang the way tests\regress\compiler-1018-p2\run-probe.ps1 does.

.EXAMPLE
    .\run.ps1 qry2_01_hole_arith
    .\run.ps1 qry2_04_upsert322_binds -Extra @('--sqlite','android') -Clang
#>
[CmdletBinding()]
param(
    [Parameter(Mandatory)] [string] $Case,
    [string[]] $Extra = @(),
    [switch] $NoDump,
    [switch] $Clang,
    [switch] $Asan,
    [string] $Dilc = ''
)

$ErrorActionPreference = 'Continue'
$root = '.'
$dilc = if ($Dilc) { $Dilc } elseif ($Asan) { Join-Path $root 'build\dilc-asan\dilc.exe' } else { Join-Path $root 'build\dilc-host\dilc.exe' }
$out  = Join-Path $root ("build\compiler-1019\qry2\" + $Case)
$qry  = Join-Path $PSScriptRoot ($Case + '.qry')
New-Item -ItemType Directory -Force -Path $out | Out-Null

Write-Host "=== $Case  (dilc $($Extra -join ' '))"
$log  = (& $dilc @Extra $qry -o $out 2>&1 | ForEach-Object { "$_" } | Out-String).Trim()
$code = $LASTEXITCODE
Write-Host "dilc exit $code"
if ($log) { Write-Host $log }

if (-not $NoDump) {
    Write-Host "--- dump"
    $d = (& $dilc @Extra --dump-qry $qry 2>&1 | ForEach-Object { "$_" } | Out-String).Trim()
    Write-Host $d
}

if ($Clang -and $code -eq 0) {
    $sdk = if ($env:ANDROID_SDK_ROOT) { $env:ANDROID_SDK_ROOT }
           elseif ($env:ANDROID_HOME) { $env:ANDROID_HOME }
           else { Join-Path $env:LOCALAPPDATA 'Android\Sdk' }
    $ndk = Get-ChildItem (Join-Path $sdk 'ndk') -Directory | Sort-Object { [version]$_.Name } | Select-Object -Last 1
    $clangExe = Join-Path $ndk.FullName 'toolchains\llvm\prebuilt\windows-x86_64\bin\clang++.exe'
    $cpp = Join-Path $out ($Case + '.qry.cpp')
    $diag = (& $clangExe --target=aarch64-linux-android24 -fsyntax-only -std=c++17 `
                -fno-exceptions -fno-rtti -Wall -Wextra `
                "-I$root" "-I$out" "-I$PSScriptRoot" `
                $cpp 2>&1 | ForEach-Object { "$_" } | Out-String).Trim()
    $ccode = $LASTEXITCODE
    if ($ccode -eq 0 -and $diag -eq '') { Write-Host 'clang clean' } else { Write-Host "clang exit $ccode"; Write-Host $diag }
}
exit $code
