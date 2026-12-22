<#
.SYNOPSIS
    emit1 (dilc review 2026-10-19) probe runner. Runs build\dilc-host\dilc.exe on
    one probe .dil from this directory, writes output into
    build\compiler-1019\emit1\<stem>\, then syntax-checks the generated C++ with
    the NDK clang (-fsyntax-only -Wall -Wextra). With -Msvc it also compiles the
    .cpp with cl /std:c++17 /permissive- /EHsc /c (vcvars64 from VS 18).

.EXAMPLE
    .\run-probe.ps1 kw_names.dil
    .\run-probe.ps1 kw_names.dil -Msvc
    .\run-probe.ps1 kw_names.dil -NoSyntaxCheck -Extra @('--check')
#>
[CmdletBinding()]
param(
    [Parameter(Mandatory)] [string] $Case,
    [switch] $NoSyntaxCheck,
    [switch] $Msvc,
    [string] $Style = 'material',
    [string[]] $Extra = @()
)

$ErrorActionPreference = 'Stop'
$root = '.'
$dilc = Join-Path $root 'build\dilc-host\dilc.exe'
$base = [IO.Path]::GetFileNameWithoutExtension($Case)
$out  = Join-Path $root ("build\compiler-1019\emit1\" + $base)
$dil  = Join-Path $PSScriptRoot $Case
New-Item -ItemType Directory -Force $out | Out-Null

# The controls the probe may use, generated once per style into a shared dir
# and copied in (gen-controls.ps1 does the real work).
$ctrl = Join-Path $root ("build\compiler-1019\emit1\_controls-" + $Style)
if (-not (Test-Path (Join-Path $ctrl 'Button.dil.h')))
{
    New-Item -ItemType Directory -Force $ctrl | Out-Null
    & (Join-Path $root 'tests\controls-core\gen-controls.ps1') -Dilc $dilc -Out $ctrl -Style $Style | Out-Null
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
            "-I$root" "-I$out" "-I$ctrl" `
            $cpp 2>&1 | ForEach-Object { "$_" } | Out-String).Trim()
$ccode = $LASTEXITCODE
$ErrorActionPreference = $prev
if ($ccode -eq 0 -and $diag -eq '') { Write-Host 'clang clean' } else { Write-Host "clang exit $ccode"; Write-Host $diag }

if ($Msvc)
{
    $vcvars = 'C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat'
    $objdir = Join-Path $out 'msvc'
    New-Item -ItemType Directory -Force $objdir | Out-Null
    $cmd = "`"$vcvars`" >nul && cl /nologo /std:c++17 /permissive- /EHsc /c /W3 /I`"$root`" /I`"$out`" /I`"$ctrl`" /Fo`"$objdir\\`" `"$cpp`""
    $prev = $ErrorActionPreference
    $ErrorActionPreference = 'Continue'
    $mdiag = (& cmd.exe /c $cmd 2>&1 | ForEach-Object { "$_" } | Out-String).Trim()
    $mcode = $LASTEXITCODE
    $ErrorActionPreference = $prev
    if ($mcode -eq 0) { Write-Host 'msvc ok'; if ($mdiag) { Write-Host $mdiag } } else { Write-Host "msvc exit $mcode"; Write-Host $mdiag }
    if ($mcode -ne 0) { exit $mcode }
}
exit $ccode
