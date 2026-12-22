<#
.SYNOPSIS
    Controls audit (2026-10-18): builds and runs the whole sweep — perf, sizes
    and peek per style (Release), memory (Debug, CRT heap), and the ASAN input
    storms per style — into build\controls-audit-out\. See findings.md.

.EXAMPLE
    .\tests\regress\controls-audit-1018\run.ps1                 # everything
    .\tests\regress\controls-audit-1018\run.ps1 -Styles material
    .\tests\regress\controls-audit-1018\run.ps1 -NoAsan -NoMem  # perf only

.NOTES
    One style's Release build + runs is a few minutes; the full sweep (6
    styles, ASAN builds included) is on the order of 40 minutes. Both build
    directories are left reconfigured for material at the end.
#>
[CmdletBinding()]
param(
    [string[]] $Styles = @('material', 'fluent', 'cupertino', 'materialyou', 'material2', 'simple'),
    [switch] $NoAsan,
    [switch] $NoMem,
    [switch] $Rebuild
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent (Split-Path -Parent (Split-Path -Parent $PSScriptRoot))
Set-Location $root

$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs      = & $vswhere -latest -products * -property installationPath
$cmake   = Join-Path $vs 'Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe'
# The ASAN runtime DLL lives beside the compiler.
$msvcBin = Get-ChildItem "$vs\VC\Tools\MSVC\*\bin\Hostx64\x64" -Directory | Select-Object -Last 1 -ExpandProperty FullName
$env:PATH = "$msvcBin;$env:PATH"

$out = Join-Path $root 'build\controls-audit-out'
New-Item -ItemType Directory -Force $out | Out-Null

python tests/regress/controls-audit-1018/gen_probes.py

function Build([string] $dir, [string] $style, [string] $config, [string[]] $extra) {
    if ($Rebuild -and (Test-Path $dir)) { Remove-Item -Recurse -Force $dir }
    & $cmake -S tests/regress/controls-audit-1018 -B $dir -A x64 -DDIL_PREBUILT_DILC=ON `
        "-DDIL_AUDIT_STYLE=$style" @extra 2>&1 | Out-Null
    $o = & $cmake --build $dir --config $config --parallel -- /nologo /verbosity:minimal 2>&1
    if ($LASTEXITCODE) {
        $o | Where-Object { "$_" -match 'error' } | Select-Object -First 20
        throw "build failed: $dir $style $config"
    }
}

foreach ($s in $Styles) {
    Write-Host "== ${s}: Release (perf, sizes, peek)" -ForegroundColor Cyan
    Build build/controls-audit $s Release @()
    & build/controls-audit/Release/controls_audit.exe --peek --csv "$out\peek-$s.csv" > "$out\peek-$s.txt" 2>&1
    & build/controls-audit/Release/controls_audit.exe --perf --sizes --csv "$out\perf-$s.csv" > "$out\perf-$s.txt" 2>&1
    if ($s -eq 'material') {
        & build/controls-audit/Release/controls_audit.exe --gallery > "$out\gallery-release.txt" 2>&1
    }

    if (-not $NoMem -and $s -eq 'material') {
        Write-Host "== ${s}: Debug (memory, leaks, gallery storm)" -ForegroundColor Cyan
        Build build/controls-audit $s Debug @()
        & build/controls-audit/Debug/controls_audit.exe --mem --csv "$out\mem-$s.csv" > "$out\mem-$s.txt" 2>&1
        & build/controls-audit/Debug/controls_audit.exe --gallery > "$out\gallery-debug.txt" 2>&1
        & build/controls-audit/Debug/controls_audit.exe --exercise > "$out\exercise-debug.txt" 2>&1
    }

    if (-not $NoAsan) {
        Write-Host "== ${s}: ASAN (exercise + gallery storms)" -ForegroundColor Cyan
        Build build/controls-audit-asan $s Release @('-DDIL_AUDIT_ASAN=ON')
        & build/controls-audit-asan/Release/controls_audit.exe --exercise --gallery > "$out\asan-$s.txt" 2>&1
        if ($LASTEXITCODE) { Write-Warning "ASAN run exited $LASTEXITCODE for $s -- read $out\asan-$s.txt" }
    }
}

# Leave both trees on the default style.
if ($Styles[-1] -ne 'material') {
    Build build/controls-audit material Release @()
    if (-not $NoAsan) { Build build/controls-audit-asan material Release @('-DDIL_AUDIT_ASAN=ON') }
}
Write-Host "done; tables in $out" -ForegroundColor Green
