<#
.SYNOPSIS
    The fifth audit's pictures and checks (audit-five.dil, audit_five.cpp) in
    every style.

.DESCRIPTION
    As shoot.ps1. The pictures go beside the others in
    build\controls-audit-shots\<style>\:
      n-*  the pages of audit-five.dil, light and dark
      t-*  every gallery and audit-extra page at 1.5x text size
      f-*  pages whose picture after a live light/dark flip differs from one
           started in that mode (a "FLIP <page> <mode> <pixels>" line each)
    -Only new|text|flip runs one part.

.EXAMPLE
    .\tools\controls-audit\pictures\shoot-five.ps1
    .\tools\controls-audit\pictures\shoot-five.ps1 -Styles neu,fluent -Only flip
#>
param(
    [string[]] $Styles = @('simple', 'material', 'material2', 'materialp', 'materialyou', 'fluent', 'cupertino', 'neu'),
    [switch] $NoSheets,
    [string] $Only = '',
    [string] $Lang = ''
)
$ErrorActionPreference = 'Continue'
$root = (Resolve-Path (Join-Path $PSScriptRoot '..\..\..')).Path
$Styles = @($Styles | ForEach-Object { $_ -split ',' } | Where-Object { $_ })
$dilc = Join-Path $root 'build\dilc\bin\dilc.exe'
$icons = Join-Path $root 'samples\controlsgallery\icons'
$shots = if ($Lang) { "build\controls-audit-shots-$Lang" } else { 'build\controls-audit-shots' }
$env:DIL_AUDIT_LANG = $Lang
$env:DIL_AUDIT_ONLY = $Only
$env:DIL_AUDIT_SHOTS = if ($Lang) { Join-Path $root $shots } else { '' }

foreach ($style in $Styles) {
    $tag  = if ($style -ne 'material') { "-$style" } else { '' }
    $work = Join-Path $root "build\dtest-tools-controls-audit-pictures-audit-five$tag"
    $gen  = Join-Path $work 'gen'
    New-Item -ItemType Directory -Force -Path $gen | Out-Null
    $manifest = Join-Path $work 'icons.manifest'
    $lines = Get-ChildItem $icons -Filter *.svg | ForEach-Object { "icons/$($_.Name)`t$($_.FullName -replace '\\', '/')" }
    [IO.File]::WriteAllLines($manifest, $lines)
    & $dilc --compile-icons $manifest -o $gen
    if ($LASTEXITCODE -ne 0) { Write-Host "${style}: dilc --compile-icons failed"; continue }

    # dtest-run compiles the probe's own .dil only: what it imports goes in beside it.
    $failed = $false
    foreach ($dil in @((Join-Path $root 'samples\controlsgallery\gallery.dil'), (Join-Path $PSScriptRoot 'audit-extra.dil'))) {
        & $dilc $dil -o $gen --controls (Join-Path $root 'dil\controls') --style $style
        if ($LASTEXITCODE -ne 0) { Write-Host "${style}: dilc failed on $dil"; $failed = $true }
    }
    if ($failed) { continue }

    $out = Join-Path $root "$shots\$style"
    New-Item -ItemType Directory -Force -Path $out | Out-Null
    Get-ChildItem $out -Filter 'f-*.png' | Remove-Item -Confirm:$false
    $env:DIL_AUDIT_OUT = $out
    $log = try {
        & (Join-Path $root 'tests\regress\dtest-run.ps1') -Dir '..\..\tools\controls-audit\pictures' `
            -Dil 'audit-five.dil' -Cpp 'audit_five.cpp' -Style $style -TestArgs '-update-goldens' 2>&1 | ForEach-Object { "$_" }
    } catch { "$_" }
    $code = $LASTEXITCODE
    $n = @(Get-ChildItem $out -Filter '?-*.png' | Where-Object { $_.Name -match '^[ntf]-' }).Count
    Write-Host ("{0,-12} exit {1}  {2} pictures" -f $style, $code, $n)
    $log | Where-Object { $_ -match '^FLIP ' } | ForEach-Object { Write-Host "    $_" }
    if ($code -ne 0) { $log | Select-Object -Last 25 | ForEach-Object { Write-Host "    $_" } }
}
if (-not $NoSheets) {
    python (Join-Path $PSScriptRoot 'sheets.py') 'n-' 't-'
}
