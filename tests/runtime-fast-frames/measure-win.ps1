<#
.SYNOPSIS
    Fast frames (2026-10-20): idle CPU of a Windows DIL app. Starts the exe,
    lets it settle, samples its CPU for -Seconds, prints the average as a share
    of one core and of the machine, and the busiest thread, then closes it.

.EXAMPLE
    .\tests\runtime-fast-frames\measure-win.ps1 -Exe an app's files
    .\tests\runtime-fast-frames\measure-win.ps1 -Exe an app's files -NoFast
#>
[CmdletBinding()]
param(
    [Parameter(Mandatory)] [string] $Exe,
    [int] $Settle = 8,
    [int] $Seconds = 40,
    [switch] $NoFast,
    [string] $Label = ''
)
$ErrorActionPreference = 'Stop'
$exePath = (Resolve-Path $Exe).Path
if ($NoFast) { $env:DIL_NO_FAST = '1' } else { Remove-Item Env:DIL_NO_FAST -ErrorAction SilentlyContinue }
$p = Start-Process -FilePath $exePath -WorkingDirectory (Split-Path $exePath) -PassThru
Remove-Item Env:DIL_NO_FAST -ErrorAction SilentlyContinue
try {
    Start-Sleep -Seconds $Settle
    $p.Refresh()
    $t0 = $p.TotalProcessorTime
    $th0 = @{}
    foreach ($t in $p.Threads) { $th0[$t.Id] = $t.TotalProcessorTime }
    $samples = @()
    for ($i = 0; $i -lt $Seconds / 2; $i++) {
        $c0 = $p.TotalProcessorTime
        Start-Sleep -Seconds 2
        $p.Refresh()
        $samples += [math]::Round((($p.TotalProcessorTime - $c0).TotalSeconds / 2 * 100), 1)
    }
    $p.Refresh()
    $cores = (Get-CimInstance Win32_Processor | Measure-Object NumberOfLogicalProcessors -Sum).Sum
    $sec = ($p.TotalProcessorTime - $t0).TotalSeconds
    $busy = $p.Threads | ForEach-Object {
        $b = $th0[$_.Id]
        if ($b) { [pscustomobject]@{ Id = $_.Id; Pct = [math]::Round((($_.TotalProcessorTime - $b).TotalSeconds / $Seconds * 100), 1) } }
    } | Sort-Object Pct -Descending | Select-Object -First 1
    "{0}: {1:N1}% of one core = {2:N2}% of the machine ({3} logical); busiest thread {4:N1}%" -f `
        ($(if ($Label) { $Label } else { $Exe + $(if ($NoFast) { ' (DIL_NO_FAST)' } else { '' }) })), `
        ($sec / $Seconds * 100), ($sec / $Seconds / $cores * 100), $cores, $busy.Pct
    "  per 2 s (% of a core): " + ($samples -join ' ')
}
finally {
    if (-not $p.HasExited) { $p.CloseMainWindow() | Out-Null; Start-Sleep -Seconds 2 }
    if (-not $p.HasExited) { $p.Kill() }
}
