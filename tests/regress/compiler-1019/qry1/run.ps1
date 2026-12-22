<#
.SYNOPSIS
    qry1 review probe runner (dilc compiler review 2026-10-19, area qry1: the
    .qry front end). Compiles one probe .qry from this directory with
    build\dilc-host\dilc.exe into build\compiler-1019\qry1\<stem>\ and prints
    the exit code and every message. -Dump runs --dump-qry instead; -Clang
    syntax-checks the generated <stem>.qry.cpp with the NDK clang (the recipe
    of tests\regress\compiler-1018-p2\run-probe.ps1); -Android adds
    --sqlite android; -Asan uses build\dilc-asan\dilc.exe.

.EXAMPLE
    .\run.ps1 p01_hole_arith.qry
    .\run.ps1 p01_hole_arith.qry -Clang
    .\run.ps1 p05_diamond_use.qry -Dump
#>
[CmdletBinding()]
param(
    [Parameter(Mandatory)] [string] $Case,
    [switch] $Dump,
    [switch] $Clang,
    [switch] $Android,
    [switch] $Asan,
    [string] $Dilc = '',
    [string[]] $Extra = @()
)

$root = '.'
$dilc = if ($Dilc) { $Dilc } elseif ($Asan) { Join-Path $root 'build\dilc-asan\dilc.exe' } else { Join-Path $root 'build\dilc-host\dilc.exe' }
$qry  = if ([IO.Path]::IsPathRooted($Case)) { $Case } else { Join-Path $PSScriptRoot $Case }
$stem = [IO.Path]::GetFileNameWithoutExtension($Case)
$out  = Join-Path $root "build\compiler-1019\qry1\$stem"
New-Item -ItemType Directory -Force -Path $out | Out-Null

$argv = @()
if ($Dump) { $argv += @('--dump-qry', $qry) } else { $argv += @($qry, '-o', $out) }
if ($Android) { $argv += @('--sqlite', 'android') }
$argv += $Extra

$ErrorActionPreference = 'Continue'
$sw  = [Diagnostics.Stopwatch]::StartNew()
$log = (& $dilc @argv 2>&1 | ForEach-Object { "$_" } | Out-String).TrimEnd()
$code = $LASTEXITCODE
$sw.Stop()
Write-Host ("dilc exit {0}  ({1} ms)" -f $code, $sw.ElapsedMilliseconds)
if ($log) { Write-Host $log }
if (-not $Clang -or $code -ne 0 -or $Dump) { exit $code }

$sdk = if ($env:ANDROID_SDK_ROOT) { $env:ANDROID_SDK_ROOT }
       elseif ($env:ANDROID_HOME) { $env:ANDROID_HOME }
       else { Join-Path $env:LOCALAPPDATA 'Android\Sdk' }
$ndk = Get-ChildItem (Join-Path $sdk 'ndk') -Directory | Sort-Object { [version]$_.Name } | Select-Object -Last 1
$clangExe = Join-Path $ndk.FullName 'toolchains\llvm\prebuilt\windows-x86_64\bin\clang++.exe'

$cpp  = Join-Path $out ($stem + '.qry.cpp')
$diag = (& $clangExe --target=aarch64-linux-android24 -fsyntax-only -std=c++17 `
            -fno-exceptions -fno-rtti -Wall -Wextra `
            "-I$root" "-I$out" `
            $cpp 2>&1 | ForEach-Object { "$_" } | Out-String).Trim()
$ccode = $LASTEXITCODE
if ($ccode -eq 0 -and $diag -eq '') { Write-Host 'clang clean' } else { Write-Host "clang exit $ccode"; Write-Host $diag }
exit $ccode
