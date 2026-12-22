<#
.SYNOPSIS
    Dragging inside something scaled or turned, from the review of 2026-11-11f:
    a DragHandler's, a MouseArea's and a PinchHandler's target move by what the
    finger went in their parent's coordinates, and a Flickable scrolls along
    its own axes, in its own units.
    A dil::test probe, built and run by tests\regress\dtest-run.ps1.

.EXAMPLE
    .\tests\runtime-input\xform-drag-1111-dtest.ps1
#>
[CmdletBinding()]
param([switch] $Quiet)   # tests\dil-test.ps1 passes it; dtest-run.ps1 has no quiet mode

$ErrorActionPreference = 'Stop'
$run = Join-Path (Split-Path -Parent $PSScriptRoot) 'regress\dtest-run.ps1'
& $run -Dir '..\runtime-input' -Dil 'xform-drag-1111-probe.dil' -Cpp 'xform_drag_1111_probe_dtest.cpp'
exit $LASTEXITCODE
