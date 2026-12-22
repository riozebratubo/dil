<#
.SYNOPSIS
    What a Text reports about itself, from the comparison with the reference of
    2026-11-11g: contentWidth and contentHeight by name, lineCount and
    truncated of what is painted (not of the last layout made), implicitWidth
    read from a function, and a line cut anywhere without its hanging blank.
    A dil::test probe, built and run by tests\regress\dtest-run.ps1.

.EXAMPLE
    .\tests\text-layout\text-report-1111-dtest.ps1
#>
[CmdletBinding()]
param([switch] $Quiet)   # tests\dil-test.ps1 passes it; dtest-run.ps1 has no quiet mode

$ErrorActionPreference = 'Stop'
$run = Join-Path (Split-Path -Parent $PSScriptRoot) 'regress\dtest-run.ps1'
& $run -Dir '..\text-layout' -Dil 'text-report-1111-probe.dil' -Cpp 'text_report_1111_probe_dtest.cpp'
exit $LASTEXITCODE
