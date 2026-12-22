<#
.SYNOPSIS
    s3 fix round (dilc review 2026-10-19): runs a dilc of your choice over the
    sema3 / sema4 review probes (or any directory of .dil files), the same way
    sema3\run-probe.ps1 and sema4\run-probe.ps1 do -- dilc into
    <Out>\<dir>\<probe>\, then the NDK clang -fsyntax-only -Wall -Wextra on the
    .dil.cpp -- and prints one block per probe: dilc's output and clang's verdict.
    Those runners are pinned to build\dilc-host; this one takes -Dilc.

.EXAMPLE
    pwsh -File tests\regress\compiler-1019\s3\fix\run-probes.ps1 -Dir sema3
    pwsh -File tests\regress\compiler-1019\s3\fix\run-probes.ps1 -Dir sema4 -Filter ternary
#>
[CmdletBinding()]
param(
    [string] $Dilc = 'build\fix1019-s3\dilc.exe',
    [string] $Dir = 'sema3',
    [string] $Filter = '',
    [string] $Out = 'build\fix1019-s3\probes'
)
$ErrorActionPreference = 'Stop'
$root = '.'
$dilc = Join-Path $root $Dilc
$src  = Join-Path (Split-Path $PSScriptRoot -Parent | Split-Path -Parent) $Dir
$base = Join-Path $root (Join-Path $Out $Dir)
$ctl  = Join-Path $root (Join-Path $Out '_controls')
New-Item -ItemType Directory -Force $base | Out-Null
if (-not (Test-Path (Join-Path $ctl 'Button.dil.h'))) {
    New-Item -ItemType Directory -Force $ctl | Out-Null
    & (Join-Path $root 'tests\controls-core\gen-controls.ps1') -Dilc $dilc -Out $ctl | Out-Null
}
$sdk = if ($env:ANDROID_SDK_ROOT) { $env:ANDROID_SDK_ROOT }
       elseif ($env:ANDROID_HOME) { $env:ANDROID_HOME }
       else { Join-Path $env:LOCALAPPDATA 'Android\Sdk' }
$ndk = Get-ChildItem (Join-Path $sdk 'ndk') -Directory | Sort-Object { [version]$_.Name } | Select-Object -Last 1
$clang = Join-Path $ndk.FullName 'toolchains\llvm\prebuilt\windows-x86_64\bin\clang++.exe'

foreach ($f in Get-ChildItem $src -Filter *.dil | Sort-Object Name) {
    if ($Filter -and -not $f.Name.Contains($Filter)) { continue }
    $name = [IO.Path]::GetFileNameWithoutExtension($f.Name)
    $out  = Join-Path $base $name
    New-Item -ItemType Directory -Force $out | Out-Null
    $prev = $ErrorActionPreference
    $ErrorActionPreference = 'Continue'
    $log  = (& $dilc $f.FullName -o $out --controls (Join-Path $root 'dil\controls') --style material 2>&1 |
             ForEach-Object { "$_" } | Out-String).Trim()
    $code = $LASTEXITCODE
    $ErrorActionPreference = $prev
    "==== $($f.Name): dilc exit $code"
    if ($log) { $log }
    if ($code -ne 0) { continue }
    $cpp = Join-Path $out ($name + '.dil.cpp')
    $ErrorActionPreference = 'Continue'
    $diag = (& $clang --target=aarch64-linux-android24 -fsyntax-only -std=c++17 `
                -fno-exceptions -fno-rtti -Wall -Wextra "-I$root" "-I$out" "-I$ctl" `
                $cpp 2>&1 | ForEach-Object { "$_" } | Out-String).Trim()
    $cc = $LASTEXITCODE
    $ErrorActionPreference = $prev
    if ($cc -eq 0 -and $diag -eq '') { 'clang clean' } else { "clang exit $cc"; $diag }
}
