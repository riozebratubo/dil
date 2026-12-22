<#
.SYNOPSIS
    compiler-1019 "parse" area probe runner. Runs build\dilc-host\dilc.exe on
    one probe .dil from this directory into build\compiler-1019\parse\out\,
    then (unless -Check or -NoSyntaxCheck) syntax-checks the generated C++
    with the NDK clang, the way tests\regress\compiler-1018-p2\run-probe.ps1
    does. The controls must have been generated into
    build\compiler-1019\parse\ctl first (tests\controls-core\gen-controls.ps1).

.EXAMPLE
    .\run.ps1 p01_enum_huge.dil
    .\run.ps1 p03_signal_noparen.dil -Check
    .\run.ps1 p09a_a11y_state.dil -Extra @('--accessibility')
    .\run.ps1 p05_slot_twice_inherit.dil -Asan -Check
#>
[CmdletBinding()]
param(
    [Parameter(Mandatory)] [string] $Case,
    [switch] $Check,
    [switch] $NoSyntaxCheck,
    [switch] $Asan,
    [string[]] $Extra = @(),
    # Another dilc than build\dilc-host's (the fix round's own, say).
    [string] $Dilc = ''
)

$ErrorActionPreference = 'Stop'
$root = '.'
$dilc = if ($Dilc) { $Dilc } elseif ($Asan) { Join-Path $root 'build\dilc-asan\dilc.exe' } else { Join-Path $root 'build\dilc-host\dilc.exe' }
$out  = Join-Path $root 'build\compiler-1019\parse\out'
$ctl  = Join-Path $root 'build\compiler-1019\parse\ctl'
$dil  = Join-Path $PSScriptRoot $Case
New-Item -ItemType Directory -Force $out | Out-Null

$args = @($dil, '-o', $out, '--controls', (Join-Path $root 'dil\controls'), '--style', 'material')
if ($Check) { $args += '--check' }
$args += $Extra

$prev = $ErrorActionPreference
$ErrorActionPreference = 'Continue'
$sw = [Diagnostics.Stopwatch]::StartNew()
$log  = (& $dilc @args 2>&1 | ForEach-Object { "$_" } | Out-String).Trim()
$code = $LASTEXITCODE
$sw.Stop()
$ErrorActionPreference = $prev
Write-Host ("dilc exit {0} ({1:n2} s)" -f $code, $sw.Elapsed.TotalSeconds)
if ($log) { Write-Host $log }
if ($code -ne 0 -or $Check -or $NoSyntaxCheck) { exit $code }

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
            "-I$root" "-I$out" "-I$ctl" `
            $cpp 2>&1 | ForEach-Object { "$_" } | Out-String).Trim()
$ccode = $LASTEXITCODE
$ErrorActionPreference = $prev
if ($ccode -eq 0 -and $diag -eq '') { Write-Host 'clang clean' } else { Write-Host "clang exit $ccode"; Write-Host $diag }
exit $ccode
