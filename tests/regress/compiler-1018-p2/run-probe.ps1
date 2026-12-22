<#
.SYNOPSIS
    Pass-2 emit review probe runner. Runs dilc on one probe .dil from this
    directory, writes output into out-emit\, then syntax-checks the generated
    C++ with the NDK clang (-fsyntax-only -Wall -Wextra), the same way
    tests\regress\compiler-1018\cases.ps1 does.

.EXAMPLE
    .\run-probe.ps1 emit_probe1.dil
    .\run-probe.ps1 emit_probe1.dil -NoSyntaxCheck
#>
[CmdletBinding()]
param(
    [Parameter(Mandatory)] [string] $Case,
    [switch] $NoSyntaxCheck,
    [string[]] $Extra = @()
)

$ErrorActionPreference = 'Stop'
$root = '.'
$dilc = Join-Path $root 'build\dilc\bin\dilc.exe'
$out  = Join-Path $PSScriptRoot 'out-emit'
$dil  = Join-Path $PSScriptRoot $Case

$prev = $ErrorActionPreference
$ErrorActionPreference = 'Continue'
$log  = (& $dilc $dil -o $out --controls (Join-Path $root 'dil\controls') --style material @Extra 2>&1 | ForEach-Object { "$_" } | Out-String).Trim()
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

$base = [IO.Path]::GetFileNameWithoutExtension($Case)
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
