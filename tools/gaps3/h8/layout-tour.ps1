<#
.SYNOPSIS
    The demo preview tapped through every page tab and back, with
    the layout counters dumped (-Dump) or under --check-layout (-Check), which
    compares each incremental pass with a whole-tree pass and prints any item
    the two placed differently.

.EXAMPLE
    .\tools\gaps3\h8\layout-tour.ps1 -Check
    .\tools\gaps3\h8\layout-tour.ps1 -Dump tools\gaps3\h8\tour-after.txt
#>
param(
    [switch] $Check,
    [string] $Dump = '',
    [int]    $Frames = 900
)
$ErrorActionPreference = 'Stop'
$root = Split-Path (Split-Path (Split-Path $PSScriptRoot -Parent) -Parent) -Parent
$exe  = Join-Path $root 'build\arm64-v8a-demo\dil-preview\bin\dil-preview.exe'

# The page tabs, in device px (the shot is the device at 417 / 1080).
$tabs = @('381,389', '648,389', '865,389', '142,508', '404,508', '650,508', '878,508',
          '135,627', '368,627', '596,627', '795,627', '163,746', '438,746', '127,389')
$args = @('--no-watch', '--no-panel', '--frames', "$Frames", '--frame-time', '16ms', '--tap-delay', '0.5',
          '--shot', (Join-Path $PSScriptRoot 'tour.bmp'))
foreach ($t in $tabs) { $args += @('--tap', $t) }
if ($Check) { $args += '--check-layout' }
if ($Dump) { $args += @('--dump-inspect', $Dump) }
$out = Join-Path $PSScriptRoot 'tour-out.txt'
$p = Start-Process -FilePath $exe -ArgumentList $args -PassThru -WorkingDirectory $root -RedirectStandardOutput $out
if (-not $p.WaitForExit(300000)) { $p.Kill(); throw 'timed out' }
"exit $($p.ExitCode)"
$lines = Get-Content $out
$bad = @($lines | Where-Object { $_ -match 'layout check' })
"layout check lines: $($bad.Count)"
$bad | Select-Object -First 20
if ($Dump) {
    $m = 0; $a = 0; $n = 0
    foreach ($l in (Get-Content $Dump | Where-Object { $_ -match '^frame ' })) {
        if ($l -match 'measure\s+(\d+)\s+arrange\s+(\d+)') { $m += [int]$Matches[1]; $a += [int]$Matches[2]; $n++ }
    }
    "frames that did work: $n, measures $m, arranges $a"
}
