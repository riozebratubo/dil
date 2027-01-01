# Runs width-probe.dil in the styles named, printing its PROBE lines and
# writing a picture of each to build\controls-audit-shots\crops\width-probe-<style>.png.
#
#   .\tools\controls-audit\probes\run-width.ps1 simple,material2
param([string[]] $Styles = @('simple', 'material2'))
$root = (Resolve-Path (Join-Path $PSScriptRoot '..\..\..')).Path
$Styles = @($Styles | ForEach-Object { $_ -split ',' } | Where-Object { $_ })
New-Item -ItemType Directory -Force -Path (Join-Path $root 'build\controls-audit-shots\crops') | Out-Null
foreach ($st in $Styles) {
    "== $st"
    $env:DIL_PROBE_SHOT = Join-Path $root "build\controls-audit-shots\crops\width-probe-$st.png"
    try {
        & (Join-Path $root 'tests\regress\dtest-run.ps1') -Dir '..\..\tools\controls-audit\probes' -Dil 'width-probe.dil' `
            -Cpp 'width_probe_dtest.cpp' -Style $st -TestArgs '-update-goldens' 2>&1 |
            Where-Object { "$_" -match 'PROBE|error|FAIL|SIG' }
    } catch { "$_" }
}
$env:DIL_PROBE_SHOT = ''
