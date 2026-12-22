<#
.SYNOPSIS
    sema4 review probe runner (dilc compiler review 2026-10-19). Runs the
    release dilc (build\dilc-host\dilc.exe) on one probe .dil from this
    directory, writes output into build\compiler-1019\sema4\<case>\, then
    syntax-checks the generated C++ with the NDK clang (-fsyntax-only -Wall
    -Wextra), the same recipe as tests\regress\compiler-1018-p2\run-probe.ps1.
    The controls must have been generated into build\compiler-1019\sema4\_inc
    first (gen-controls.ps1 -Dilc build\dilc-host\dilc.exe -Out <that dir>).

.EXAMPLE
    .\run-probe.ps1 tc_inner_plain.dil
    .\run-probe.ps1 tc_inner_plain.dil -Check          # --check only
    .\run-probe.ps1 tc_inner_plain.dil -NoSyntaxCheck
#>
[CmdletBinding()]
param(
    [Parameter(Mandatory)] [string] $Case,
    [switch] $NoSyntaxCheck,
    [switch] $Check,
    [string] $Style = 'material',
    [string[]] $Extra = @()
)

$ErrorActionPreference = 'Stop'
$root = '.'
$dilc = Join-Path $root 'build\dilc-host\dilc.exe'
$base = [IO.Path]::GetFileNameWithoutExtension($Case)
$outRoot = Join-Path $root 'build\compiler-1019\sema4'
$out  = Join-Path $outRoot $base
$inc  = Join-Path $outRoot '_inc'
$dil  = Join-Path $PSScriptRoot $Case
New-Item -ItemType Directory -Force $out | Out-Null

$args2 = @($dil, '-o', $out, '--controls', (Join-Path $root 'dil\controls'), '--style', $Style)
if ($Check) { $args2 += '--check' }
$args2 += $Extra

$prev = $ErrorActionPreference
$ErrorActionPreference = 'Continue'
$log  = (& $dilc @args2 2>&1 | ForEach-Object { "$_" } | Out-String).Trim()
$code = $LASTEXITCODE
$ErrorActionPreference = $prev
Write-Host "dilc exit $code"
if ($log) { Write-Host $log }
$log | Set-Content (Join-Path $out 'dilc.log')
if ($code -ne 0) { exit $code }
if ($NoSyntaxCheck -or $Check) { exit 0 }

$sdk = if ($env:ANDROID_SDK_ROOT) { $env:ANDROID_SDK_ROOT }
       elseif ($env:ANDROID_HOME) { $env:ANDROID_HOME }
       else { Join-Path $env:LOCALAPPDATA 'Android\Sdk' }
$ndk = Get-ChildItem (Join-Path $sdk 'ndk') -Directory | Sort-Object { [version]$_.Name } | Select-Object -Last 1
$clang = Join-Path $ndk.FullName 'toolchains\llvm\prebuilt\windows-x86_64\bin\clang++.exe'

$cpps = Get-ChildItem $out -Filter '*.dil.cpp'
$worst = 0
foreach ($cpp in $cpps) {
    $prev = $ErrorActionPreference
    $ErrorActionPreference = 'Continue'
    $diag = (& $clang --target=aarch64-linux-android24 -fsyntax-only -std=c++17 `
                -fno-exceptions -fno-rtti -Wall -Wextra `
                "-I$root" "-I$out" "-I$inc" `
                $cpp.FullName 2>&1 | ForEach-Object { "$_" } | Out-String).Trim()
    $ccode = $LASTEXITCODE
    $ErrorActionPreference = $prev
    if ($ccode -eq 0 -and $diag -eq '') { Write-Host "clang clean: $($cpp.Name)" }
    else { Write-Host "clang exit $ccode ($($cpp.Name))"; Write-Host $diag; if ($ccode -gt $worst) { $worst = $ccode } }
    $diag | Set-Content (Join-Path $out ($cpp.BaseName + '.clang.log'))
}
exit $worst
