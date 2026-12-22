<#
.SYNOPSIS
    Runs probe.ps1 over a list of review probes (relative to compiler-1019\) and
    prints one line per probe: dilc exit / clang verdict, and the first lines of
    output. s1 fix round.
.EXAMPLE
    .\run-probes.ps1 sema1\multieffect_blur.dil emit1\px_in_builtin.dil
#>
[CmdletBinding(PositionalBinding = $false)]
param(
    [Parameter(ValueFromRemainingArguments)] [string[]] $Probes,
    [string[]] $Extra = @(),
    [string] $Out = 'build\fix1019-s1\probe',
    [int] $Lines = 6
)
$base = Split-Path $PSScriptRoot -Parent | Split-Path -Parent
foreach ($p in $Probes) {
    $path = Join-Path $base $p
    $args2 = @{ Case = $path; Out = $Out }
    if ($Extra.Count) { $args2.Extra = $Extra }
    $res = (& (Join-Path $PSScriptRoot 'probe.ps1') @args2 *>&1 | ForEach-Object { "$_" })
    Write-Host "=== $p"
    $res | Select-Object -First $Lines | ForEach-Object { Write-Host "    $_" }
}
