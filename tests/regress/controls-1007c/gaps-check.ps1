# Compiles each gaps\*.dil with dilc (material). These are ported idioms:
# one that FAILS to compile is a confirmed API gap / hole.
#   .\tests\regress\controls-1007c\gaps-check.ps1
$ErrorActionPreference = 'Continue'
$root = Split-Path -Parent (Split-Path -Parent (Split-Path -Parent $PSScriptRoot))
$dilc = if ($env:DILC) { $env:DILC } else { Join-Path $root 'build\dilc\bin\dilc.exe' }
if (-not (Test-Path $dilc)) { throw "no dilc at $dilc" }
$gen = Join-Path $root 'build\dtest-controls-1007c\gaps-gen'
New-Item -ItemType Directory -Force -Path $gen | Out-Null
$ctl = Join-Path $root 'dil\controls'
foreach ($f in Get-ChildItem (Join-Path $PSScriptRoot 'gaps') -Filter '*.dil') {
    $out = & $dilc $f.FullName -o $gen --controls $ctl --style material 2>&1
    if ($LASTEXITCODE -ne 0) {
        Write-Host "FAIL  $($f.Name)"
        $out | ForEach-Object { Write-Host "      $_" }
    } else {
        Write-Host "ok    $($f.Name)"
    }
}
