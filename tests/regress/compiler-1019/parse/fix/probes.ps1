<#
.SYNOPSIS
    Runs every review probe in tests\regress\compiler-1019\parse\ through
    parse\run.ps1 with -Check and the given dilc, and prints each one's
    diagnostics in one block -- the fix round's before/after view of the
    parse area (dilc review 2026-10-19).

.EXAMPLE
    pwsh -File tests\regress\compiler-1019\parse\fix\probes.ps1 -Dilc build\fix1019-parse\dilc.exe
#>
[CmdletBinding()]
param([string] $Dilc = 'build\fix1019-parse\dilc.exe')

$dir = Split-Path $PSScriptRoot -Parent
$n = 0
foreach ($p in Get-ChildItem $dir -Filter 'p*.dil' | Sort-Object Name) {
    if ($p.Name -match '\.fz\d+\.dil$') { continue }
    $argv = @('-NoProfile', '-File', (Join-Path $dir 'run.ps1'), $p.Name, '-Check', '-Dilc', $Dilc)
    if ($p.Name -like 'p48*') { $argv += @('-Extra', '--lint') }
    $log = (& pwsh @argv 2>&1 | ForEach-Object { "$_" } | Out-String).Trim()
    Write-Host "== $($p.Name)"
    ($log -split "`n") | Select-Object -First 8 | ForEach-Object { Write-Host "   $_" }
    $n++
}
Write-Host "$n probes"
