<#
.SYNOPSIS
    Scene-graph question (2026-10-20): where a full build's time goes on the
    Windows host. Starts the exe with DIL_FRAMES=1 and DIL_FORCE_BUILD=<mode>
    (see dil_app_win32.cpp FrameLog::force), lets it run, closes it, and prints
    the frame log's "phases per build" lines. No mouse or keyboard input.

    Mode 0 = the app as it is (idle: usually nothing logged); 1 = every frame
    built (caches kept; an unchanged frame is not drawn); 2 = and drawn whole;
    3 = and every layout and recording thrown away first.

.EXAMPLE
    .\tools\scene-graph-measure\measure-win.ps1 -Exe an app's files -Mode 1
#>
[CmdletBinding()]
param(
    [Parameter(Mandatory)] [string] $Exe,
    [int] $Mode = 1,
    [int] $Seconds = 12,
    # the app's log folder: %LOCALAPPDATA%\<App>\logs
    [Parameter(Mandatory)] [string] $LogDir,
    [string] $Save = ''
)
$ErrorActionPreference = 'Stop'
$exePath = (Resolve-Path $Exe).Path
$since = Get-Date
$env:DIL_FRAMES = '1'
if ($Mode -gt 0) { $env:DIL_FORCE_BUILD = "$Mode" } else { Remove-Item Env:DIL_FORCE_BUILD -ErrorAction SilentlyContinue }
$p = Start-Process -FilePath $exePath -ArgumentList '--log' -WorkingDirectory (Split-Path $exePath) -PassThru
Remove-Item Env:DIL_FRAMES, Env:DIL_FORCE_BUILD -ErrorAction SilentlyContinue
try { Start-Sleep -Seconds $Seconds }
finally {
    if (-not $p.HasExited) { $p.CloseMainWindow() | Out-Null; Start-Sleep -Seconds 2 }
    if (-not $p.HasExited) { $p.Kill() }
}
$log = Get-ChildItem $LogDir -File | Where-Object { $_.LastWriteTime -ge $since } | Sort-Object LastWriteTime | Select-Object -Last 1
if (-not $log) { throw "no log written in $LogDir" }
$lines = Get-Content $log.FullName | Where-Object { $_ -match 'dilframe' }
if ($Save) { $lines | Set-Content $Save }
"mode $Mode, log $($log.FullName)"
$lines | Where-Object { $_ -match 'phases per build|built \d' } | Select-Object -Last 10
