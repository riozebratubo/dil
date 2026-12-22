<#
.SYNOPSIS
    Which of the members the shipped controls share -- the padding family, the
    font and icon groups, the states, click() and toggle(), the popups' says --
    each control takes, compiled with dilc alone (api_matrix.py) and compared
    with api-matrix.txt. A control that loses a member fails; one that gains
    one says so until the table is written again with -Update.

.DESCRIPTION
    From the controls review of 2026-11-15: the controls are separate files
    that each declare these members by hand, so the set a control has drifts
    from its neighbours' (a RoundButton had no click(), a MenuItem no clicked).
    The table is where they stand; the columns that are not full are the gaps.

.EXAMPLE
    .\tests\controls-core\api-matrix-test.ps1
    .\tests\controls-core\api-matrix-test.ps1 -Update
#>
[CmdletBinding()]
param([switch] $Quiet, [switch] $Update)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$dilc = if ($env:DILC) { $env:DILC } else { Join-Path $root 'build\dilc\bin\dilc.exe' }
if (-not (Test-Path $dilc)) { throw "no dilc at $dilc; build first (.\build.ps1)" }
$work = Join-Path $root 'build\api-matrix'
if (Test-Path $work) { Remove-Item -Recurse -Force $work }
New-Item -ItemType Directory -Force -Path $work | Out-Null

$more = @()
if ($Update) { $more += '--update' }
$out = & python -B (Join-Path $PSScriptRoot 'api_matrix.py') $dilc (Join-Path $root 'dil\controls') $work `
    (Join-Path $PSScriptRoot 'api-matrix.txt') @more 2>&1 | ForEach-Object { "$_" }
$code = $LASTEXITCODE
if ($code -ne 0 -or -not $Quiet) { $out | Write-Host }
exit $code
