<#
.SYNOPSIS
    s1 fix-round probe runner: dilc (build\fix1019-s1\dilc.exe by default) on one
    .dil, then NDK clang -fsyntax-only -Wall -Wextra on the generated C++.
    Controls must be generated into -Out once first:
      tests\controls-core\gen-controls.ps1 -Dilc build\fix1019-s1\dilc.exe -Out build\fix1019-s1\probe
.EXAMPLE
    .\probe.ps1 ..\..\sema1\multieffect_blur.dil
    .\probe.ps1 x.dil -Extra @('--accessibility') -Out build\fix1019-s1\probe-a11y
#>
[CmdletBinding()]
param(
    [Parameter(Mandatory)] [string] $Case,
    [string] $Dilc = 'build\fix1019-s1\dilc.exe',
    [string] $Out = 'build\fix1019-s1\probe',
    [switch] $NoSyntaxCheck,
    [string[]] $Extra = @()
)
$ErrorActionPreference = 'Stop'
$root = '.'
$dilcExe = Join-Path $root $Dilc
$outDir = Join-Path $root $Out
$dil = (Resolve-Path $Case).Path
if (-not (Test-Path $outDir)) { New-Item -ItemType Directory -Force $outDir | Out-Null }
$prev = $ErrorActionPreference
$ErrorActionPreference = 'Continue'
$log = (& $dilcExe $dil -o $outDir --controls (Join-Path $root 'dil\controls') --style material @Extra 2>&1 | ForEach-Object { "$_" } | Out-String).Trim()
$code = $LASTEXITCODE
$ErrorActionPreference = $prev
Write-Host "dilc exit $code"
if ($log) { Write-Host $log }
if ($code -ne 0) { exit $code }
if ($NoSyntaxCheck) { exit 0 }
$sdk = if ($env:ANDROID_SDK_ROOT) { $env:ANDROID_SDK_ROOT } elseif ($env:ANDROID_HOME) { $env:ANDROID_HOME } else { Join-Path $env:LOCALAPPDATA 'Android\Sdk' }
$ndk = Get-ChildItem (Join-Path $sdk 'ndk') -Directory | Sort-Object { [version]$_.Name } | Select-Object -Last 1
$clang = Join-Path $ndk.FullName 'toolchains\llvm\prebuilt\windows-x86_64\bin\clang++.exe'
$base = [IO.Path]::GetFileNameWithoutExtension($dil)
$cpp = Join-Path $outDir ($base + '.dil.cpp')
$ErrorActionPreference = 'Continue'
$diag = (& $clang --target=aarch64-linux-android24 -fsyntax-only -std=c++17 -fno-exceptions -fno-rtti -Wall -Wextra "-I$root" "-I$outDir" $cpp 2>&1 | ForEach-Object { "$_" } | Out-String).Trim()
$ccode = $LASTEXITCODE
$ErrorActionPreference = $prev
if ($ccode -eq 0 -and $diag -eq '') { Write-Host 'clang clean' } else { Write-Host "clang exit $ccode"; Write-Host $diag }
exit $ccode
