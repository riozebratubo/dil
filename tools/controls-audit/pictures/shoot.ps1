<#
.SYNOPSIS
    Photographs the audit pages (audit-shots.dil) in every style, light and
    dark, headless, and lays them side by side.

.DESCRIPTION
    Builds audit_shots.cpp through tests\regress\dtest-run.ps1 (the shared
    per-style control objects, so only this suite compiles), runs it with
    -update-goldens so every page is written as a PNG into
    build\controls-audit-shots\<style>\, then sheets.py makes the contact
    sheets in build\controls-audit-shots\sheets\.

.EXAMPLE
    .\tools\controls-audit\pictures\shoot.ps1
    .\tools\controls-audit\pictures\shoot.ps1 -Styles neu,fluent
#>
param(
    [string[]] $Styles = @('simple', 'material', 'material2', 'materialp', 'materialyou', 'fluent', 'cupertino', 'neu'),
    [switch] $NoSheets,
    # A language to lay the pages out in ("ar": right to left); its pictures go
    # to build\controls-audit-shots-<lang>\.
    [string] $Lang = '',
    # The phone pages at this width (dp) instead of 412; its pictures go to
    # build\controls-audit-shots-w<width>\.
    [int] $Width = 0
)
$ErrorActionPreference = 'Continue'
$root = (Resolve-Path (Join-Path $PSScriptRoot '..\..\..')).Path
$Styles = @($Styles | ForEach-Object { $_ -split ',' } | Where-Object { $_ })
$dilc = Join-Path $root 'build\dilc\bin\dilc.exe'
$icons = Join-Path $root 'samples\controlsgallery\icons'
$tagged = (@($(if ($Lang) { $Lang }), $(if ($Width -gt 0) { "w$Width" })) | Where-Object { $_ }) -join '-'
$shots = if ($tagged) { "build\controls-audit-shots-$tagged" } else { 'build\controls-audit-shots' }
$env:DIL_AUDIT_LANG = $Lang
$env:DIL_AUDIT_WIDTH = if ($Width -gt 0) { "$Width" } else { '' }
$env:DIL_AUDIT_SHOTS = if ($tagged) { Join-Path $root $shots } else { '' }

foreach ($style in $Styles) {
    $tag  = if ($style -ne 'material') { "-$style" } else { '' }
    $work = Join-Path $root "build\dtest-tools-controls-audit-pictures-audit-shots$tag"
    $gen  = Join-Path $work 'gen'
    New-Item -ItemType Directory -Force -Path $gen | Out-Null
    # The gallery's icons, compiled into the table the controls look names up in.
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
    $env:DIL_AUDIT_OUT = $out
    $log = try {
        & (Join-Path $root 'tests\regress\dtest-run.ps1') -Dir '..\..\tools\controls-audit\pictures' `
            -Dil 'audit-shots.dil' -Cpp 'audit_shots.cpp' -Style $style -TestArgs '-update-goldens' 2>&1 | ForEach-Object { "$_" }
    } catch { "$_" }
    $n = @(Get-ChildItem $out -Filter *.png).Count
    Write-Host ("{0,-12} exit {1}  {2} pictures" -f $style, $LASTEXITCODE, $n)
    if ($LASTEXITCODE -ne 0) { $log | Select-Object -Last 25 | ForEach-Object { Write-Host "    $_" } }
}
if (-not $NoSheets) {
    python (Join-Path $PSScriptRoot 'sheets.py')
    python (Join-Path $PSScriptRoot 'states.py')
}
