<#
.SYNOPSIS
    sema2 review probe runner (dilc review 2026-10-19, area sema2: repeats,
    ListModel, DelegateModel, Binding/Behavior, Request/Query, animations).
    Runs build\dilc-host\dilc.exe on one probe .dil from this directory, writes
    output into build\compiler-1019\sema2\, then syntax-checks the generated
    C++ with the NDK clang (-fsyntax-only -Wall -Wextra), the same way
    tests\regress\compiler-1018-p2\run-probe.ps1 does.

    The controls must be generated into the out dir first:
      tests\controls-core\gen-controls.ps1 -Dilc build\dilc-host\dilc.exe -Out build\compiler-1019\sema2

.EXAMPLE
    .\run-probe.ps1 rt_forin_writeback.dil
    .\run-probe.ps1 lm_color_words.dil -Check            # dilc --check only
    .\run-probe.ps1 q_in_delegate.dil -Extra @('--queries', 'q_in_delegate.qry')
    .\run-probe.ps1 a11y_instance.dil -Extra @('--accessibility')
#>
[CmdletBinding()]
param(
    [Parameter(Mandatory)] [string] $Case,
    [switch] $NoSyntaxCheck,
    [switch] $Check,
    [switch] $Asan,
    # A sub-directory of the out dir holding controls generated with other
    # flags (e.g. 'a11y' for --accessibility): the probe is compiled there.
    [string] $OutSub = '',
    [string[]] $Extra = @()
)

$ErrorActionPreference = 'Stop'
$root = '.'
$dilc = if ($Asan) { Join-Path $root 'build\dilc-asan\dilc.exe' } else { Join-Path $root 'build\dilc-host\dilc.exe' }
$out  = Join-Path $root 'build\compiler-1019\sema2'
if ($OutSub) { $out = Join-Path $out $OutSub }
$dil  = Join-Path $PSScriptRoot $Case
New-Item -ItemType Directory -Force -Path $out | Out-Null

# .qry / .req beside the probe are given by file name in -Extra; resolve them
# here, and compile each into the out dir first so the generated .dil.h finds
# its <name>.qry.h / <name>.req.h at the clang step.
$resolved = @()
foreach ($x in $Extra) {
    if (($x -like '*.qry' -or $x -like '*.req' -or $x -like '*.nav') -and -not [IO.Path]::IsPathRooted($x)) {
        $full = Join-Path $PSScriptRoot $x
        $resolved += $full
        $prev = $ErrorActionPreference
        $ErrorActionPreference = 'Continue'
        $flog = (& $dilc $full -o $out 2>&1 | ForEach-Object { "$_" } | Out-String).Trim()
        $fcode = $LASTEXITCODE
        $ErrorActionPreference = $prev
        if ($fcode -ne 0) { Write-Host "(${x}: dilc exit $fcode)"; if ($flog) { Write-Host $flog } }
    } else {
        $resolved += $x
    }
}
$args = @($dil, '-o', $out, '--controls', (Join-Path $root 'dil\controls'), '--style', 'material') + $resolved
if ($Check) { $args += '--check' }

$prev = $ErrorActionPreference
$ErrorActionPreference = 'Continue'
$log  = (& $dilc @args 2>&1 | ForEach-Object { "$_" } | Out-String).Trim()
$code = $LASTEXITCODE
$ErrorActionPreference = $prev
Write-Host "dilc exit $code"
if ($log) { Write-Host $log }
if ($code -ne 0) { exit $code }
if ($NoSyntaxCheck -or $Check) { exit 0 }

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
