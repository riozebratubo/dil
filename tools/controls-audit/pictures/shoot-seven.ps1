<#
.SYNOPSIS
    The seventh audit's run (audit-seven.dil, audit_seven.cpp) in every style:
    each page's accessibility tree as text, and some pages photographed at
    display scales 1.25, 1.5 and 1.75.

.DESCRIPTION
    Builds through tests\regress\dtest-run.ps1 -Accessibility (its own control
    objects: the first run of a style compiles them) and runs with
    -update-goldens. Output in build\controls-audit-shots\<style>\:
    a11y-<page>.txt (read by ..\a11y_report.py) and z-<page>-<scale>-light.png
    (sheets.py 'z-' lays them side by side).

.EXAMPLE
    .\tools\controls-audit\pictures\shoot-seven.ps1
    .\tools\controls-audit\pictures\shoot-seven.ps1 -Styles neu,fluent -Only tree
#>
param(
    [string[]] $Styles = @('simple', 'material', 'material2', 'materialp', 'materialyou', 'fluent', 'cupertino', 'neu'),
    [switch] $NoSheets,
    # tree or scale: one of the two.
    [string] $Only = ''
)
$ErrorActionPreference = 'Continue'
$root = (Resolve-Path (Join-Path $PSScriptRoot '..\..\..')).Path
$Styles = @($Styles | ForEach-Object { $_ -split ',' } | Where-Object { $_ })
$dilc = Join-Path $root 'build\dilc\bin\dilc.exe'
$icons = Join-Path $root 'samples\controlsgallery\icons'
$env:DIL_AUDIT_ONLY = $Only
$env:DIL_AUDIT_SHOTS = ''

foreach ($style in $Styles) {
    $tag  = if ($style -ne 'material') { "-$style" } else { '' }
    $work = Join-Path $root "build\dtest-tools-controls-audit-pictures-audit-seven$tag"
    $gen  = Join-Path $work 'gen'
    New-Item -ItemType Directory -Force -Path $gen | Out-Null
    $manifest = Join-Path $work 'icons.manifest'
    $lines = Get-ChildItem $icons -Filter *.svg | ForEach-Object { "icons/$($_.Name)`t$($_.FullName -replace '\\', '/')" }
    [IO.File]::WriteAllLines($manifest, $lines)
    & $dilc --compile-icons $manifest -o $gen
    if ($LASTEXITCODE -ne 0) { Write-Host "${style}: dilc --compile-icons failed"; continue }

    # dtest-run compiles the probe's own .dil only: what it imports goes in beside it.
    $failed = $false
    foreach ($dil in @((Join-Path $root 'samples\controlsgallery\gallery.dil'), (Join-Path $PSScriptRoot 'audit-extra.dil'),
                       (Join-Path $PSScriptRoot 'audit-five.dil'), (Join-Path $PSScriptRoot 'audit-six.dil'))) {
        & $dilc $dil -o $gen --controls (Join-Path $root 'dil\controls') --style $style --accessibility
        if ($LASTEXITCODE -ne 0) { Write-Host "${style}: dilc failed on $dil"; $failed = $true }
    }
    if ($failed) { continue }

    $out = Join-Path $root "build\controls-audit-shots\$style"
    New-Item -ItemType Directory -Force -Path $out | Out-Null
    $env:DIL_AUDIT_OUT = $out
    $log = try {
        & (Join-Path $root 'tests\regress\dtest-run.ps1') -Dir '..\..\tools\controls-audit\pictures' `
            -Dil 'audit-seven.dil' -Cpp 'audit_seven.cpp' -Style $style -Accessibility -TestArgs '-update-goldens' 2>&1 | ForEach-Object { "$_" }
    } catch { "$_" }
    $code = $LASTEXITCODE
    $t = @(Get-ChildItem $out -Filter 'a11y-*.txt').Count
    $z = @(Get-ChildItem $out -Filter 'z-*.png').Count
    Write-Host ("{0,-12} exit {1}  {2} trees, {3} pictures" -f $style, $code, $t, $z)
    if ($code -ne 0) { $log | Select-Object -Last 25 | ForEach-Object { Write-Host "    $_" } }
}
if (-not $NoSheets -and $Only -ne 'tree') {
    python (Join-Path $PSScriptRoot 'sheets.py') 'z-'
}
