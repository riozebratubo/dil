<#
.SYNOPSIS
    Distance-field text (renderType: Text.DilRendering), read back as pixels
    from a real GL frame: sharp under a sixfold scale where the ordinary glyphs
    blur, about the same ink where the ordinary text puts it, and a faux bold
    that is heavier. Built and run by tests\regress\dtest-run.ps1.

.EXAMPLE
    .\tests\runtime-visuals\sdf-text-dtest.ps1
#>
[CmdletBinding()]
param([switch] $Quiet)   # tests\dil-test.ps1 passes it; dtest-run.ps1 has no quiet mode

$ErrorActionPreference = 'Stop'
$run = Join-Path (Split-Path -Parent $PSScriptRoot) 'regress\dtest-run.ps1'
& $run -Dir '..\runtime-visuals' -Dil 'sdf-text.dil' -Cpp 'sdf_text_dtest.cpp'
exit $LASTEXITCODE
