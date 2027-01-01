<#
.SYNOPSIS
    Photographs audit-long.dil (long labels, long text in popups, empty and
    degenerate controls) in every style, light and dark.

.DESCRIPTION
    As shoot.ps1, for the fourth audit's own pages: the pictures go beside the
    others in build\controls-audit-shots\<style>\ as l-*.png, and sheets.py
    lays them side by side.

.EXAMPLE
    .\tools\controls-audit\pictures\shoot-long.ps1
    .\tools\controls-audit\pictures\shoot-long.ps1 -Styles neu,fluent
#>
param(
    [string[]] $Styles = @('simple', 'material', 'material2', 'materialp', 'materialyou', 'fluent', 'cupertino', 'neu'),
    [switch] $NoSheets,
    [string] $Lang = ''
)
$ErrorActionPreference = 'Continue'
$root = (Resolve-Path (Join-Path $PSScriptRoot '..\..\..')).Path
$Styles = @($Styles | ForEach-Object { $_ -split ',' } | Where-Object { $_ })
$dilc = Join-Path $root 'build\dilc\bin\dilc.exe'
$icons = Join-Path $root 'samples\controlsgallery\icons'
$shots = if ($Lang) { "build\controls-audit-shots-$Lang" } else { 'build\controls-audit-shots' }
$env:DIL_AUDIT_LANG = $Lang
$env:DIL_AUDIT_SHOTS = if ($Lang) { Join-Path $root $shots } else { '' }

foreach ($style in $Styles) {
    $tag  = if ($style -ne 'material') { "-$style" } else { '' }
    $work = Join-Path $root "build\dtest-tools-controls-audit-pictures-audit-long$tag"
    $gen  = Join-Path $work 'gen'
    New-Item -ItemType Directory -Force -Path $gen | Out-Null
    $manifest = Join-Path $work 'icons.manifest'
    $lines = Get-ChildItem $icons -Filter *.svg | ForEach-Object { "icons/$($_.Name)`t$($_.FullName -replace '\\', '/')" }
    [IO.File]::WriteAllLines($manifest, $lines)
    & $dilc --compile-icons $manifest -o $gen
    if ($LASTEXITCODE -ne 0) { Write-Host "${style}: dilc --compile-icons failed"; continue }

    $out = Join-Path $root "$shots\$style"
    New-Item -ItemType Directory -Force -Path $out | Out-Null
    $env:DIL_AUDIT_OUT = $out
    $log = try {
        & (Join-Path $root 'tests\regress\dtest-run.ps1') -Dir '..\..\tools\controls-audit\pictures' `
            -Dil 'audit-long.dil' -Cpp 'audit_long.cpp' -Style $style -TestArgs '-update-goldens' 2>&1 | ForEach-Object { "$_" }
    } catch { "$_" }
    $n = @(Get-ChildItem $out -Filter 'l-*.png').Count
    Write-Host ("{0,-12} exit {1}  {2} pictures" -f $style, $LASTEXITCODE, $n)
    if ($LASTEXITCODE -ne 0) { $log | Select-Object -Last 25 | ForEach-Object { Write-Host "    $_" } }
}
if (-not $NoSheets) {
    python (Join-Path $PSScriptRoot 'sheets.py')
}
