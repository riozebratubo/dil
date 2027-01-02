# Runs the eighth audit's probes (scroll, text, align, rest) in the styles
# named and keeps each one's PROBE lines in
# build\controls-audit-shots\eight\<probe>-<style>.txt, with a picture where a
# probe takes one. (The text probe copies and pastes, in the test screen's own
# clipboard: the system's is not touched.)
#
#   .\tools\controls-audit\probes\run-eight.ps1 [-Styles simple,neu] [-Probes align,rest]
param(
    [string[]] $Styles = @('simple', 'material', 'material2', 'materialp', 'materialyou', 'fluent', 'cupertino', 'neu'),
    [string[]] $Probes = @('scroll', 'text', 'align', 'rest')
)
$root = (Resolve-Path (Join-Path $PSScriptRoot '..\..\..')).Path
$Styles = @($Styles | ForEach-Object { $_ -split ',' } | Where-Object { $_ })
$Probes = @($Probes | ForEach-Object { $_ -split ',' } | Where-Object { $_ })
$out = Join-Path $root 'build\controls-audit-shots\eight'
New-Item -ItemType Directory -Force -Path $out | Out-Null
foreach ($st in $Styles) {
    foreach ($p in $Probes) {
        "== $p $st"
        $env:DIL_PROBE_SHOT  = Join-Path $out "$p-$st.png"
        $env:DIL_PROBE_SHOTS = Join-Path $out $st
        New-Item -ItemType Directory -Force -Path $env:DIL_PROBE_SHOTS | Out-Null
        try {
            & (Join-Path $root 'tests\regress\dtest-run.ps1') -Dir '..\..\tools\controls-audit\probes' -Dil "$p-probe.dil" `
                -Cpp "${p}_probe_dtest.cpp" -Style $st -TestArgs '-update-goldens' 2>&1 |
                Where-Object { "$_" -match 'PROBE|error|FAIL|SIG' } | ForEach-Object { "$_" } |
                Set-Content -Path (Join-Path $out "$p-$st.txt")
        } catch { "$_" }
        Get-Content (Join-Path $out "$p-$st.txt") | Where-Object { $_ -match 'error|FAIL|SIG' }
    }
}
$env:DIL_PROBE_SHOT = ''
$env:DIL_PROBE_SHOTS = ''
