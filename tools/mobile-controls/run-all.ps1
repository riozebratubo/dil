<#
.SYNOPSIS
    Runs the six mobile-control suites of
    tests\regress\mobile-1123 in the given styles, writing pictures to
    tests\regress\mobile-1123\shots\<style>-*.actual.png.

.EXAMPLE
    .\tools\mobile-controls\run-all.ps1 -Styles material,fluent
#>
param(
    [string[]] $Styles = @('material', 'materialyou', 'material2', 'fluent', 'cupertino', 'simple'),
    [string[]] $Suites = @('skeleton', 'nav', 'autocomplete', 'appbar', 'pull', 'sheet')
)
$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$summary = @()
foreach ($style in $Styles) {
    $env:MOB_SHOT_STYLE = $style
    foreach ($suite in $Suites) {
        $out = & (Join-Path $root 'tests\regress\dtest-run.ps1') -Dir mobile-1123 -Dil "$suite-probe.dil" `
            -Cpp "$($suite)_dtest.cpp" -Style $style 2>&1 | Out-String
        $line = ($out -split "`n" | Where-Object { $_ -match '^Totals:' } | Select-Object -Last 1)
        if (-not $line) { $line = 'BUILD FAILED: ' + (($out -split "`n" | Where-Object { $_ -match 'error' } | Select-Object -First 3) -join ' | ') }
        $fails = ($out -split "`n" | Where-Object { $_ -match '^FAIL!' }) -join ' | '
        $summary += "{0,-12} {1,-13} {2} {3}" -f $style, $suite, $line.Trim(), $fails
    }
}
$summary
