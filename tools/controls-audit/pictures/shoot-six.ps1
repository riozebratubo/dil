<#
.SYNOPSIS
    Photographs the sixth audit's pages (audit-six.dil) in every style, light
    and dark, headless: the same controls on three surfaces, popups at the
    screen's edges, the dialogs in a short window.

.DESCRIPTION
    Builds audit_six.cpp through tests\regress\dtest-run.ps1 and runs it with
    -update-goldens; the pictures are s-*.png in
    build\controls-audit-shots\<style>\, beside the other audits', and
    sheets.py lays them side by side in ...\sheets\.

.EXAMPLE
    .\tools\controls-audit\pictures\shoot-six.ps1
    .\tools\controls-audit\pictures\shoot-six.ps1 -Styles neu,fluent -Only edges
#>
param(
    [string[]] $Styles = @('simple', 'material', 'material2', 'materialp', 'materialyou', 'fluent', 'cupertino', 'neu'),
    [switch] $NoSheets,
    # surfaces, edges or short: one group of pages.
    [string] $Only = ''
)
$ErrorActionPreference = 'Continue'
$root = (Resolve-Path (Join-Path $PSScriptRoot '..\..\..')).Path
$Styles = @($Styles | ForEach-Object { $_ -split ',' } | Where-Object { $_ })
$env:DIL_AUDIT_ONLY = $Only
$env:DIL_AUDIT_SHOTS = ''

foreach ($style in $Styles) {
    $out = Join-Path $root "build\controls-audit-shots\$style"
    New-Item -ItemType Directory -Force -Path $out | Out-Null
    $env:DIL_AUDIT_OUT = $out
    $log = try {
        & (Join-Path $root 'tests\regress\dtest-run.ps1') -Dir '..\..\tools\controls-audit\pictures' `
            -Dil 'audit-six.dil' -Cpp 'audit_six.cpp' -Style $style -TestArgs '-update-goldens' 2>&1 | ForEach-Object { "$_" }
    } catch { "$_" }
    $code = $LASTEXITCODE
    $n = @(Get-ChildItem $out -Filter 's-*.png').Count
    Write-Host ("{0,-12} exit {1}  {2} pictures" -f $style, $code, $n)
    if ($code -ne 0) { $log | Select-Object -Last 25 | ForEach-Object { Write-Host "    $_" } }
}
if (-not $NoSheets) {
    python (Join-Path $PSScriptRoot 'sheets.py') 's-'
}
