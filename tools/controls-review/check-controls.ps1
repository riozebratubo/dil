# Runs dilc over every control of every style (or the ones given), into a
# scratch folder: a quick "does it still compile to C++" check after editing
# dil/controls, without building anything else. Kept from the controls review
# of 2026-12-24.
#
#     .\tools\controls-review\check-controls.ps1                 # all eight styles
#     .\tools\controls-review\check-controls.ps1 -Styles fluent
param(
    [string[]] $Styles = @('simple', 'material', 'material2', 'materialp', 'materialyou', 'fluent', 'cupertino', 'neu'),
    [string] $Dilc = '',
    [string] $Out = (Join-Path $env:TEMP 'dil-controls-check')
)
$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
if (-not $Dilc) {
    $Dilc = @('build\dilc\bin\dilc.exe', 'build\dilc\dilc.exe', 'build\dilc-host\dilc.exe', 'build\dilc\Release\dilc.exe') |
        ForEach-Object { Join-Path $root $_ } | Where-Object { Test-Path $_ } | Select-Object -First 1
}
if (-not $Dilc) { throw 'no dilc.exe found under build\; pass -Dilc' }
$ctl = Join-Path $root 'dil\controls'
$bad = 0
foreach ($style in $Styles) {
    $files = @{}
    foreach ($f in Get-ChildItem (Join-Path $ctl 'common') -Filter *.dil) { $files[$f.Name] = $f }
    foreach ($f in Get-ChildItem (Join-Path $ctl $style) -Filter *.dil) { $files[$f.Name] = $f }
    $dir = Join-Path $Out $style
    if (Test-Path $dir) { Remove-Item -Recurse -Force $dir }
    New-Item -ItemType Directory -Force -Path $dir | Out-Null
    foreach ($name in ($files.Keys | Sort-Object)) {
        $log = & $Dilc $files[$name].FullName -o $dir --controls $ctl --style $style 2>&1 | ForEach-Object { "$_" }
        if ($LASTEXITCODE -ne 0) {
            $bad++
            Write-Host "== $style / $name"
            $log | Select-Object -First 12 | ForEach-Object { Write-Host "   $_" }
        }
    }
    Write-Host "$style done"
}
Write-Host "$bad failed"
exit $bad
