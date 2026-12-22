<#
.SYNOPSIS
    emit2 review probe runner (compiler review 2026-10-19). Runs
    build\dilc-host\dilc.exe on one probe .dil from this directory, writes the
    output into build\compiler-1019\emit2\out\, then syntax-checks the
    generated C++ with the NDK clang (-fsyntax-only -Wall -Wextra), the same way
    tests\regress\compiler-1018-p2\run-probe.ps1 does.

    The controls must have been generated into the out dir first:
      tests\controls-core\gen-controls.ps1 -Dilc build\dilc-host\dilc.exe -Out build\compiler-1019\emit2\out

.EXAMPLE
    .\run-probe.ps1 c01_nested_repeat.dil
    .\run-probe.ps1 c01_nested_repeat.dil -NoSyntaxCheck
    .\run-probe.ps1 c01_nested_repeat.dil -Extra @('--debug-lines')
#>
[CmdletBinding()]
param(
    [Parameter(Mandatory)] [string] $Case,
    [switch] $NoSyntaxCheck,
    [string[]] $Extra = @(),
    [string] $Out = ''
)

$ErrorActionPreference = 'Stop'
$root = '.'
$dilc = Join-Path $root 'build\dilc-host\dilc.exe'
if (-not $Out) { $Out = Join-Path $root 'build\compiler-1019\emit2\out' }
$dil  = if ([IO.Path]::IsPathRooted($Case)) { $Case } else { Join-Path $PSScriptRoot $Case }

$prev = $ErrorActionPreference
$ErrorActionPreference = 'Continue'
$log  = (& $dilc $dil -o $Out --controls (Join-Path $root 'dil\controls') --style material @Extra 2>&1 | ForEach-Object { "$_" } | Out-String).Trim()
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
$cpp = Join-Path $Out ($base + '.dil.cpp')
$prev = $ErrorActionPreference
$ErrorActionPreference = 'Continue'
$diag = (& $clang --target=aarch64-linux-android24 -fsyntax-only -std=c++17 `
            -fno-exceptions -fno-rtti -Wall -Wextra `
            "-I$root" "-I$Out" `
            $cpp 2>&1 | ForEach-Object { "$_" } | Out-String).Trim()
$ccode = $LASTEXITCODE
$ErrorActionPreference = $prev
if ($ccode -eq 0 -and $diag -eq '') { Write-Host 'clang clean' } else { Write-Host "clang exit $ccode"; Write-Host $diag }
exit $ccode
