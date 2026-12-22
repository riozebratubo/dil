<#
.SYNOPSIS
    dilc review 2026-10-19, area `reqnav`: runs one probe (.req, .nav, or a
    .dil shell compiled against a .nav) with build\dilc-host\dilc.exe, writes
    its output under build\compiler-1019\reqnav\<case>\, and syntax-checks the
    generated C++ with the NDK clang (the recipe of
    tests\regress\compiler-1018-p2\run-probe.ps1).

.EXAMPLE
    .\run-probe.ps1 req_block_std.req
    .\run-probe.ps1 nav_param_dil.nav
    .\run-probe.ps1 nav_reload_shell.dil -Nav nav_reload.nav -Also pages.dil -Dump
#>
[CmdletBinding()]
param(
    [Parameter(Mandatory)] [string] $Case,     # a .dil, .nav or .req in this folder
    [string]   $Nav = '',                      # for a .dil: the .nav it is compiled against (--routes)
    [string[]] $Also = @(),                    # for a .dil: imported .dil files compiled into the out dir first
    [switch]   $NoSyntaxCheck,
    [switch]   $Dump,                          # DILC_NAV_DUMP=1: the Navigator's generated text on stderr
    [string[]] $Extra = @(),
    [string]   $Dilc = 'build\fix1019-reqnav\dilc.exe'
)

$ErrorActionPreference = 'Stop'
$root    = '.'
$dilc    = $Dilc
$ctlsrc  = Join-Path $root 'dil\controls'
$outroot = Join-Path $root 'build\fix1019-reqnav\probes'
$ctl     = Join-Path $outroot 'controls'
$base    = [IO.Path]::GetFileNameWithoutExtension($Case)
$ext     = [IO.Path]::GetExtension($Case).ToLower()
$out     = Join-Path $outroot $base
New-Item -ItemType Directory -Force -Path $out | Out-Null
$src = if (Test-Path (Join-Path $PSScriptRoot $Case)) { Join-Path $PSScriptRoot $Case } else { Join-Path (Split-Path $PSScriptRoot) $Case }

if ($Dump) { $env:DILC_NAV_DUMP = '1' } else { Remove-Item Env:DILC_NAV_DUMP -ErrorAction SilentlyContinue }

function Invoke-Dilc([string[]] $dargs) {
    $prev = $ErrorActionPreference
    $ErrorActionPreference = 'Continue'
    $log  = (& $dilc @dargs 2>&1 | ForEach-Object { "$_" } | Out-String).Trim()
    $code = $LASTEXITCODE
    $ErrorActionPreference = $prev
    if ($log) { Write-Host $log }
    return $code
}

$cpps = @()
$code = 1
switch ($ext) {
    '.req' {
        $code = Invoke-Dilc (@($src, '-o', $out) + $Extra)
        $cpps = @(Join-Path $out ($base + '.req.cpp'))
    }
    '.nav' {
        $code = Invoke-Dilc (@($src, '-o', $out) + $Extra)
        $cpps = @(Join-Path $out ($base + '.nav.cpp'))
    }
    '.dil' {
        if (-not (Test-Path (Join-Path $ctl 'button.dil.h'))) {
            Write-Host "generating controls into $ctl"
            & (Join-Path $root 'tests\controls-core\gen-controls.ps1') -Dilc $dilc -Out $ctl
        }
        $rargs = @()
        if ($Nav) {
            $navsrc = if (Test-Path (Join-Path $PSScriptRoot $Nav)) { Join-Path $PSScriptRoot $Nav } else { Join-Path (Split-Path $PSScriptRoot) $Nav }
            $c0 = Invoke-Dilc @($navsrc, '-o', $out)
            if ($c0 -ne 0) { Write-Host "dilc(nav) exit $c0"; exit $c0 }
            $cpps += Join-Path $out ([IO.Path]::GetFileNameWithoutExtension($Nav) + '.nav.cpp')
            $rargs += @('--routes', $navsrc)
        }
        foreach ($a in $Also) {
            $asrc = if (Test-Path (Join-Path $PSScriptRoot $a)) { Join-Path $PSScriptRoot $a } else { Join-Path (Split-Path $PSScriptRoot) $a }
            $c1 = Invoke-Dilc (@($asrc, '-o', $out, '--controls', $ctlsrc, '--style', 'material') + $rargs)
            if ($c1 -ne 0) { Write-Host "dilc(also $a) exit $c1"; exit $c1 }
            $cpps += Join-Path $out ([IO.Path]::GetFileNameWithoutExtension($a) + '.dil.cpp')
        }
        $code = Invoke-Dilc (@($src, '-o', $out, '--controls', $ctlsrc, '--style', 'material') + $rargs + $Extra)
        $cpps += Join-Path $out ($base + '.dil.cpp')
    }
    default { throw "unknown probe kind $ext" }
}
Write-Host "dilc exit $code"
if ($code -ne 0) { exit $code }
if ($NoSyntaxCheck) { exit 0 }

$sdk = if ($env:ANDROID_SDK_ROOT) { $env:ANDROID_SDK_ROOT }
       elseif ($env:ANDROID_HOME) { $env:ANDROID_HOME }
       else { Join-Path $env:LOCALAPPDATA 'Android\Sdk' }
$ndk = Get-ChildItem (Join-Path $sdk 'ndk') -Directory | Sort-Object { [version]$_.Name } | Select-Object -Last 1
$clang = Join-Path $ndk.FullName 'toolchains\llvm\prebuilt\windows-x86_64\bin\clang++.exe'

$worst = 0
foreach ($cpp in $cpps) {
    if (-not (Test-Path $cpp)) { Write-Host "no $cpp"; $worst = 1; continue }
    $prev = $ErrorActionPreference
    $ErrorActionPreference = 'Continue'
    $diag = (& $clang --target=aarch64-linux-android24 -fsyntax-only -std=c++17 `
                -fno-exceptions -fno-rtti -Wall -Wextra `
                "-I$root" "-I$out" "-I$ctl" `
                $cpp 2>&1 | ForEach-Object { "$_" } | Out-String).Trim()
    $ccode = $LASTEXITCODE
    $ErrorActionPreference = $prev
    $name = Split-Path $cpp -Leaf
    if ($ccode -eq 0 -and $diag -eq '') { Write-Host "clang clean: $name" }
    else { Write-Host "clang exit $ccode : $name"; Write-Host $diag; if ($ccode -ne 0) { $worst = $ccode } }
}
exit $worst
