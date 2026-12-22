<#
.SYNOPSIS
    sema1 review probe runner (compiler-1019). Runs build\dilc-host\dilc.exe on
    one probe .dil from this directory, writes output into
    build\compiler-1019\sema1\out\, then syntax-checks the generated C++ with
    the NDK clang (-fsyntax-only -Wall -Wextra). Copied from
    tests\regress\compiler-1018-p2\run-probe.ps1 and pointed at the review
    binary and this area's output folder.

    The controls must be generated into the out dir once first:
      tests\controls-core\gen-controls.ps1 -Dilc build\dilc-host\dilc.exe -Out build\compiler-1019\sema1\out

.EXAMPLE
    .\run-probe.ps1 probe1.dil
    .\run-probe.ps1 probe1.dil -NoSyntaxCheck
    .\run-probe.ps1 probe1.dil -Extra @('--check')
#>
[CmdletBinding()]
param(
    [Parameter(Mandatory)] [string] $Case,
    [switch] $NoSyntaxCheck,
    [string[]] $Extra = @()
)

$ErrorActionPreference = 'Stop'
$root = '.'
$dilc = Join-Path $root 'build\dilc-host\dilc.exe'
$out  = Join-Path $root 'build\compiler-1019\sema1\out'
$dil  = Join-Path $PSScriptRoot $Case
if (-not (Test-Path $out)) { New-Item -ItemType Directory -Force $out | Out-Null }

$prev = $ErrorActionPreference
$ErrorActionPreference = 'Continue'
$log  = (& $dilc $dil -o $out --controls (Join-Path $root 'dil\controls') --style material @Extra 2>&1 | ForEach-Object { "$_" } | Out-String).Trim()
$code = $LASTEXITCODE
$ErrorActionPreference = $prev
Write-Host "dilc exit $code"
if ($log) { Write-Host $log }
if ($code -ne 0) { exit $code }
if ($NoSyntaxCheck -or ($Extra -contains '--check')) { exit 0 }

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
