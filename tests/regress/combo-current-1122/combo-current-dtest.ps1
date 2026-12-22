<#
.SYNOPSIS
    ComboBox open list marks its current row (2026-11-22): builds and runs the
    probe in every style (or the one given) and leaves the grabs in
    shots\<style>-*.actual.png. No goldens: the grabs are for looking at.

.EXAMPLE
    .\tests\regress\combo-current-1122\combo-current-dtest.ps1
    .\tests\regress\combo-current-1122\combo-current-dtest.ps1 -Style fluent
#>
[CmdletBinding()]
param([string[]] $Style = @('fluent', 'cupertino', 'material', 'materialyou', 'simple', 'material2'))

$ErrorActionPreference = 'Stop'
$run = Join-Path (Split-Path -Parent $PSScriptRoot) 'dtest-run.ps1'
New-Item -ItemType Directory -Force (Join-Path $PSScriptRoot 'shots') | Out-Null
$fail = 0
foreach ($s in $Style) {
    $env:COMBO_SHOT_STYLE = $s
    & $run -Dir 'combo-current-1122' -Dil 'combo-current-probe.dil' -Cpp 'combo_current_dtest.cpp' -Style $s
    if ($LASTEXITCODE -ne 0) { $fail++ }
}
exit $fail
