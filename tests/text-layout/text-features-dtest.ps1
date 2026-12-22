<#
.SYNOPSIS
    Text features dilc used to refuse (2026-10-26) as a dil::test probe:
    font.letterSpacing, font.wordSpacing, Font.SmallCaps, Text.AlignJustify
    and fontSizeMode, in a Text and in the editors, whose caret has to agree
    with the glyphs. Built and run by tests\regress\dtest-run.ps1.

.EXAMPLE
    .\tests\text-layout\text-features-dtest.ps1
#>
[CmdletBinding()]
param([switch] $Quiet)   # tests\dil-test.ps1 passes it; dtest-run.ps1 has no quiet mode

$ErrorActionPreference = 'Stop'
$run = Join-Path (Split-Path -Parent $PSScriptRoot) 'regress\dtest-run.ps1'
& $run -Dir '..\text-layout' -Dil 'text-features-probe.dil' -Cpp 'text_features_probe_dtest.cpp'
exit $LASTEXITCODE
