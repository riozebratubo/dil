# Runs the ninth audit's probes in the styles named and keeps each one's PROBE
# lines in build\controls-audit-shots\nine\<probe>-<style>.txt (the accent
# probe also a picture beside it):
#   contract  which signals a click, a tap, a key and a written value fire, and
#             whether a screen's binding outlives the user's own change
#   pointer   right and middle buttons, a pen, two fingers, controls inside
#             rows, what lets a click through to what is under it
#   accent    Material.accent written on a container: who follows it
#   closed    popups that are shut: do they swallow clicks
#
#   .\tools\controls-audit\probes\run-nine.ps1 [-Styles simple,neu] [-Probes contract,accent]
# nine_diff.py then puts the styles side by side.
param(
    [string[]] $Styles = @('simple', 'material', 'material2', 'materialp', 'materialyou', 'fluent', 'cupertino', 'neu'),
    [string[]] $Probes = @('contract', 'pointer', 'accent', 'closed')
)
$root = (Resolve-Path (Join-Path $PSScriptRoot '..\..\..')).Path
$Styles = @($Styles | ForEach-Object { $_ -split ',' } | Where-Object { $_ })
$Probes = @($Probes | ForEach-Object { $_ -split ',' } | Where-Object { $_ })
$out = Join-Path $root 'build\controls-audit-shots\nine'
New-Item -ItemType Directory -Force -Path $out | Out-Null
foreach ($st in $Styles) {
    foreach ($p in $Probes) {
        "== $p $st"
        $env:DIL_PROBE_SHOT = Join-Path $out "$p-$st.png"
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
