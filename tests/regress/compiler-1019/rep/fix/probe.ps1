<#
.SYNOPSIS
    fix round `rep` (2026-10-20) probe runner: one .dil through a chosen dilc
    (default build\fix1019-rep\dilc.exe), output into build\fix1019-rep\probe\,
    then the NDK clang -fsyntax-only -Wall -Wextra over the generated .cpp.
    The controls are generated into the out dir once (-Controls forces again).

.EXAMPLE
    .\probe.ps1 ..\..\emit2\e2_conn_in_block.dil
    .\probe.ps1 x.dil -NoSyntaxCheck
#>
[CmdletBinding()]
param(
    [Parameter(Mandatory)] [string] $Case,
    [string] $Dilc = 'build\fix1019-rep\dilc.exe',
    [string] $Out = 'build\fix1019-rep\probe',
    [switch] $NoSyntaxCheck,
    [switch] $Controls,
    [string[]] $Extra = @()
)
$ErrorActionPreference = 'Stop'
$root = '.'
$dilcPath = if ([IO.Path]::IsPathRooted($Dilc)) { $Dilc } else { Join-Path $root $Dilc }
$outPath  = if ([IO.Path]::IsPathRooted($Out)) { $Out } else { Join-Path $root $Out }
$dil      = (Resolve-Path $Case).Path
New-Item -ItemType Directory -Force $outPath | Out-Null
if ($Controls -or -not (Test-Path (Join-Path $outPath 'button.dil.h'))) {
    & (Join-Path $root 'tests\controls-core\gen-controls.ps1') -Dilc $dilcPath -Out $outPath | Out-Null
}
$prev = $ErrorActionPreference
$ErrorActionPreference = 'Continue'
$log  = (& $dilcPath $dil -o $outPath --controls (Join-Path $root 'dil\controls') --style material @Extra 2>&1 | ForEach-Object { "$_" } | Out-String).Trim()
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
$base = [IO.Path]::GetFileNameWithoutExtension($dil)
$cpp = Join-Path $outPath ($base + '.dil.cpp')
$ErrorActionPreference = 'Continue'
$diag = (& $clang --target=aarch64-linux-android24 -fsyntax-only -std=c++17 `
            -fno-exceptions -fno-rtti -Wall -Wextra "-I$root" "-I$outPath" `
            $cpp 2>&1 | ForEach-Object { "$_" } | Out-String).Trim()
$ccode = $LASTEXITCODE
$ErrorActionPreference = $prev
if ($ccode -eq 0 -and $diag -eq '') { Write-Host 'clang clean' } else { Write-Host "clang exit $ccode"; Write-Host $diag }
exit $ccode
