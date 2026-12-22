<#
.SYNOPSIS
    ColorPicker and ColorPickerPalette (2026-11-18): the inline picker, the
    presets, sizes, taps, arrow keys and the custom swatch. A dil::test probe,
    built and run by tests\regress\dtest-run.ps1.

.EXAMPLE
    .\tests\controls-pick\color-picker-dtest.ps1
#>
[CmdletBinding()]
param([switch] $Quiet)   # tests\dil-test.ps1 passes it; dtest-run.ps1 has no quiet mode

$ErrorActionPreference = 'Stop'
$run = Join-Path (Split-Path -Parent $PSScriptRoot) 'regress\dtest-run.ps1'
& $run -Dir '..\controls-pick' -Dil 'color-picker-probe.dil' -Cpp 'color_picker_probe_dtest.cpp'
exit $LASTEXITCODE
