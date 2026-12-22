<#
.SYNOPSIS
    Builds the samples and the probe apps listed below with the
    current dilc, so a shared front-end change that breaks one shows up at once.

.DESCRIPTION
    One line per app in -Out (default build\sql-stage5\builds.txt): ok, or FAILED
    with the first error lines. Run in the foreground.

.EXAMPLE
    .\tests\qry-core\stage5-build-all.ps1
#>
[CmdletBinding()]
param([string]$Out = 'build\sql-stage5\builds.txt', [string[]]$Only)

$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
Set-Location $root
New-Item -ItemType Directory -Force -Path (Split-Path $Out) | Out-Null

# Each app by its folder, from the repository root (build.ps1 takes it so).
$apps = @(
    'samples\blank',
    'samples\btprobe',
    'samples\demo',
    'samples\docpage',
    'samples\fetch',
    'samples\icons',
    'samples\notes',
    'samples\pickprobe',
    'samples\reorderprobe',
    'samples\sql',
    'samples\winprobe',
    'tests\qry-core\qryapp',
    'tests\net-req\reqapp',
    'tests\regress\canvas-probe'
)

$lines = @()
foreach ($p in $apps) {
    $label = $p
    if ($Only -and -not ($Only | Where-Object { $label -like "*$_*" })) { continue }
    $params = @{ Project = $p }
    $log = ''
    $ok = $true
    try { $log = & .\build.ps1 @params 2>&1 | Out-String; $ok = ($LASTEXITCODE -eq 0) }
    catch { $ok = $false; $log = "$log`n$($_.Exception.Message)" }
    $lines += "=== ${label}: $(if ($ok) { 'ok' } else { 'FAILED' })"
    if (-not $ok) {
        $lines += ($log -split "`n" | Where-Object { $_ -match 'error|FAILED' } | Select-Object -First 15)
    }
    Write-Host $lines[-1]
    $lines | Set-Content -Path $Out -Encoding utf8
}
$lines
