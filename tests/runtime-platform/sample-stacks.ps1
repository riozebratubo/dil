<#
.SYNOPSIS
    A poor man's profiler: starts a program, attaches cdb to it a few times
    while it runs, and prints the main thread's stack each time.

.DESCRIPTION
    Written to find why dil-preview took ~15 s to show MainScreen (v11 stage 4).
    Needs a build with symbols: set CL=/Zi and _LINK_=/DEBUG before building.

.EXAMPLE
    .\tests\runtime-platform\sample-stacks.ps1 -Exe build\arm64-v8a-demo\dil-preview\bin\dil-preview.exe `
        -ArgList 'MainScreen','--no-watch','--no-font-pull','--frames','2','--shot','build\v11s4\t.bmp'
#>
[CmdletBinding()]
param(
    [Parameter(Mandatory = $true)] [string] $Exe,
    [string[]] $ArgList = @(),
    [int] $Samples = 8,
    [double] $Every = 1.5,
    [double] $FirstAfter = 2.0,
    [int] $Frames = 25
)

$cdb = 'C:\Program Files (x86)\Windows Kits\10\Debuggers\x64\cdb.exe'
if (-not (Test-Path $cdb)) { throw "cdb not found: $cdb" }

$p = Start-Process -FilePath $Exe -ArgumentList $ArgList -PassThru -WindowStyle Hidden
Start-Sleep -Seconds $FirstAfter
for ($i = 0; $i -lt $Samples -and -not $p.HasExited; $i++) {
    "===== sample $i ====="
    & $cdb -p $p.Id -pvr -c "~0kc $Frames; qd" 2>&1 |
        Where-Object { $_ -match '^[0-9a-f]{2} ' } | ForEach-Object { $_ }
    Start-Sleep -Seconds $Every
}
if (-not $p.HasExited) { $p.WaitForExit(60000) | Out-Null }
