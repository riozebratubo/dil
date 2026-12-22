<#
.SYNOPSIS
    DatePicker / DateRangePicker / DatePickerDialog (2026-11-23): runs
    tests\regress\datepicker-1123 in the given styles, pictures to
    tests\regress\datepicker-1123\shots\<style>-*.actual.png (headless: no text).

.EXAMPLE
    .\tools\date-picker\run-all.ps1 -Styles material,fluent
#>
param(
    [string[]] $Styles = @('material', 'materialyou', 'material2', 'fluent', 'cupertino', 'simple')
)
$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$summary = @()
foreach ($style in $Styles) {
    $env:DP_SHOT_STYLE = $style
    $out = & (Join-Path $root 'tests\regress\dtest-run.ps1') -Dir datepicker-1123 -Dil 'datepicker-probe.dil' `
        -Cpp 'datepicker_dtest.cpp' -Style $style 2>&1 | Out-String
    $line = ($out -split "`n" | Where-Object { $_ -match '^Totals:' } | Select-Object -Last 1)
    if (-not $line) { $line = 'BUILD FAILED: ' + (($out -split "`n" | Where-Object { $_ -match 'error' } | Select-Object -First 3) -join ' | ') }
    $fails = ($out -split "`n" | Where-Object { $_ -match '^FAIL!' }) -join ' | '
    $summary += "{0,-12} {1} {2}" -f $style, $line.Trim(), $fails
}
$summary
