<#
.SYNOPSIS
    kern_dtest.cpp built with TEXT shaping (HarfBuzz), so the complex path's
    runs are shaped: a face whose GPOS pairs only HarfBuzz reads (Extension
    lookups, as Arial and Calibri have them) is not kerned again from its kern
    table. kern-dtest.ps1 -Shaping, under a name tests\dil-test.ps1 can list.

.EXAMPLE
    .\tests\text-layout\kern-shaping-dtest.ps1
#>
[CmdletBinding()]
param([switch] $Quiet)

$ErrorActionPreference = 'Stop'
& (Join-Path $PSScriptRoot 'kern-dtest.ps1') -Shaping -Quiet:$Quiet
exit $LASTEXITCODE
