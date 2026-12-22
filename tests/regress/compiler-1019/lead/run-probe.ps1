<#
.SYNOPSIS
    Lead's probe runner for the 2026-10-19 compiler review: dilc (build\dilc-host)
    on one probe .dil from this directory into build\compiler-1019\lead\<probe>\,
    the controls of the style generated there once, then the generated C++
    syntax-checked with the NDK clang (-fsyntax-only -Wall -Wextra), as
    tests\regress\compiler-1018-p2\run-probe.ps1 did.

.EXAMPLE
    .\run-probe.ps1 state_ternary.dil
    .\run-probe.ps1 a11y_instance_root.dil -Extra @('--accessibility')
#>
[CmdletBinding()]
param(
    [Parameter(Mandatory)] [string] $Case,
    [switch] $NoSyntaxCheck,
    [string] $Style = 'material',
    [string[]] $Extra = @()
)

$ErrorActionPreference = 'Stop'
$root = '.'
$dilc = Join-Path $root 'build\dilc-host\dilc.exe'
$base = [IO.Path]::GetFileNameWithoutExtension($Case)
$out  = Join-Path $root ("build\compiler-1019\lead\" + $base + ($Extra -join '' -replace '[^A-Za-z0-9]', ''))
$dil  = Join-Path $PSScriptRoot $Case
New-Item -ItemType Directory -Force $out | Out-Null

if (-not (Test-Path (Join-Path $out 'button.dil.h'))) {
    & (Join-Path $root 'tests\controls-core\gen-controls.ps1') -Dilc $dilc -Out $out -Style $Style | Out-Null
}

$prev = $ErrorActionPreference
$ErrorActionPreference = 'Continue'
$log  = (& $dilc $dil -o $out --controls (Join-Path $root 'dil\controls') --style $Style @Extra 2>&1 | ForEach-Object { "$_" } | Out-String).Trim()
$code = $LASTEXITCODE
$ErrorActionPreference = $prev
Write-Host "dilc exit $code"
if ($log) { Write-Host $log }
if ($code -ne 0) { exit $code }
if ($NoSyntaxCheck) { exit 0 }

$sdk = if ($env:ANDROID_SDK_ROOT) { $env:ANDROID_SDK_ROOT }
       elseif ($env:ANDROID_HOME) { $env:ANDROID_HOME }
       else { Join-Path $env:LOCALAPPDATA 'Android\Sdk' }
$ndk = Get-ChildItem (Join-Path $sdk 'ndk') -Directory | Sort-Object { [version]$_.Name } | Select-Object -Last 1
$clang = Join-Path $ndk.FullName 'toolchains\llvm\prebuilt\windows-x86_64\bin\clang++.exe'

$cpp = Join-Path $out ($base + '.dil.cpp')
$prev = $ErrorActionPreference
$ErrorActionPreference = 'Continue'
$diag = (& $clang --target=aarch64-linux-android24 -fsyntax-only -std=c++17 `
            -fno-exceptions -fno-rtti -Wall -Wextra `
            "-I$root" "-I$out" `
            $cpp 2>&1 | ForEach-Object { "$_" } | Out-String).Trim()
$ccode = $LASTEXITCODE
$ErrorActionPreference = $prev
if ($ccode -eq 0 -and $diag -eq '') { Write-Host 'clang clean' } else { Write-Host "clang exit $ccode"; Write-Host $diag }
exit $ccode
