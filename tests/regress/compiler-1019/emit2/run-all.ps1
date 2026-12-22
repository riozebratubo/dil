<#
.SYNOPSIS
    Runs every e2_*.dil probe in this folder through run-probe.ps1 and prints a
    one-line summary per probe (dilc exit, clang result). Outputs land in
    build\compiler-1019\emit2\out\. Probes that need extra flags are listed in
    $extras.

.EXAMPLE
    .\run-all.ps1
    .\run-all.ps1 -Filter rev
#>
[CmdletBinding()]
param([string] $Filter = '')

$ErrorActionPreference = 'Continue'
$extras = @{
    'e2_rev_collision.dil' = @('--namespace', 'ui')
}
$rows = @()
foreach ($f in Get-ChildItem $PSScriptRoot -Filter 'e2_*.dil' | Sort-Object Name) {
    if ($Filter -and $f.Name -notlike "*$Filter*") { continue }
    $x = @()
    if ($extras.ContainsKey($f.Name)) { $x = $extras[$f.Name] }
    $log = (& (Join-Path $PSScriptRoot 'run-probe.ps1') $f.Name -Extra $x *>&1 | ForEach-Object { "$_" } | Out-String)
    $dilc = if ($log -match 'dilc exit (\d+)') { $Matches[1] } else { '?' }
    $clang = if ($log -match 'clang clean') { 'clean' } elseif ($log -match 'clang exit (\d+)') { "exit $($Matches[1])" } else { '-' }
    $rows += [pscustomobject]@{ probe = $f.Name; dilc = $dilc; clang = $clang }
    Write-Host "==== $($f.Name): dilc $dilc, clang $clang"
    Write-Host $log.Trim()
}
Write-Host ''
Write-Host '==== summary'
$rows | Format-Table -AutoSize | Out-String | Write-Host
