<#
.SYNOPSIS
    sema3 review probe runner (dilc review 2026-10-19). Runs the HEAD-built
    build\dilc-host\dilc.exe on one probe .dil from this directory, writes the
    output into build\compiler-1019\sema3\<probe>\, then syntax-checks the
    generated C++ with the NDK clang (-fsyntax-only -Wall -Wextra), the same
    way tests\regress\compiler-1018\cases.ps1 does. Copied from
    tests\regress\compiler-1018-p2\run-probe.ps1 and pointed at dilc-host.

.EXAMPLE
    .\run-probe.ps1 s3_states_ternary.dil
    .\run-probe.ps1 s3_states_ternary.dil -Check        # --check only
    .\run-probe.ps1 s3_states_ternary.dil -NoSyntaxCheck
#>
[CmdletBinding()]
param(
    [Parameter(Mandatory)] [string] $Case,
    [switch] $Check,
    [switch] $NoSyntaxCheck,
    [string[]] $Extra = @()
)

$ErrorActionPreference = 'Stop'
$root = '.'
$dilc = Join-Path $root 'build\dilc-host\dilc.exe'
$base = [IO.Path]::GetFileNameWithoutExtension($Case)
$out  = Join-Path $root ("build\compiler-1019\sema3\" + $base)
$dil  = Join-Path $PSScriptRoot $Case
New-Item -ItemType Directory -Force $out | Out-Null

$args2 = @($dil, '-o', $out, '--controls', (Join-Path $root 'dil\controls'), '--style', 'material')
if ($Check) { $args2 += '--check' }
$args2 += $Extra

$prev = $ErrorActionPreference
$ErrorActionPreference = 'Continue'
$log  = (& $dilc @args2 2>&1 | ForEach-Object { "$_" } | Out-String).Trim()
$code = $LASTEXITCODE
$ErrorActionPreference = $prev
Write-Host "dilc exit $code"
if ($log) { Write-Host $log }
if ($code -ne 0) { exit $code }
if ($Check -or $NoSyntaxCheck) { exit 0 }

# The controls the probe uses are generated once, into a shared dir beside
# the probe dirs, and found through a second -I.
$ctl = Join-Path $root 'build\compiler-1019\sema3\_controls'
$gen = Join-Path $root 'tests\controls-core\gen-controls.ps1'
if (-not (Test-Path (Join-Path $ctl 'Button.dil.h'))) {
    New-Item -ItemType Directory -Force $ctl | Out-Null
    & $gen -Dilc $dilc -Out $ctl | Out-Null
}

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
            "-I$root" "-I$out" "-I$ctl" `
            $cpp 2>&1 | ForEach-Object { "$_" } | Out-String).Trim()
$ccode = $LASTEXITCODE
$ErrorActionPreference = $prev
if ($ccode -eq 0 -and $diag -eq '') { Write-Host 'clang clean' } else { Write-Host "clang exit $ccode"; Write-Host $diag }
exit $ccode
