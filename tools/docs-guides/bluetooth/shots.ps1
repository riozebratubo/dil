<#
.SYNOPSIS
    Re-takes docs/BLUETOOTH.md's screenshots from samples/btguide in the
    desktop preview, where pulse.preview.cpp provides a fake Heart Rate strap.

.DESCRIPTION
    Taps are device px at the preview's default device (zoom 0.341 on this
    machine): shot px / 0.341. --shot-delay (seconds) rather than --frames,
    because the taps play out over real time and a frame count can end the
    run before the later taps land. Each run gets a settings file of its own,
    so the remembered strap carries between runs only where it is meant to.

    .\tools\docs-guides\bluetooth\shots.ps1            # build if needed, shoot, copy to docs\images\bluetooth
#>
$ErrorActionPreference = 'Stop'
$root = Split-Path (Split-Path (Split-Path $PSScriptRoot -Parent) -Parent) -Parent
Set-Location $root
$s = 'tools\docs-guides\bluetooth\shots'
$d = 'docs\images\bluetooth'
New-Item -ItemType Directory -Force $s, $d | Out-Null
Remove-Item "$s\*.settings" -ErrorAction SilentlyContinue

$scan  = '155,519'   # Straps: Scan / Stop
$row   = '367,669'   # Straps: the first strap in the list
$heart = '199,349'   # the Heart tab
$bind  = '117,672'   # Straps: "Only this strap" (with a remembered strap)
$scan2 = '155,850'   # Straps: Scan, below the remembered pane

function Shot([string] $name, [string[]] $more)
{
    & .\tools\preview.ps1 -Project samples\btguide -NoFont Pulse @more --shot "$s\$name.bmp" 2>&1 | Select-String 'wrote|tapped'
}

Shot 'heart-no-strap'      @('--settings', "$s\a.settings", '--shot-delay', '2')
Shot 'straps-scanning'     @('--settings', "$s\b.settings", '--set', 'tab=1', '--tap', $scan, '--shot-delay', '3')
Shot 'straps-remembered'   @('--settings', "$s\c.settings", '--set', 'tab=1', '--tap', $scan, '--wait', '1500', '--tap', $row, '--wait', '1500', '--tap', $scan2, '--wait', '600', '--tap', $scan2, '--shot-delay', '7')
Shot 'heart-connected'     @('--settings', "$s\d.settings", '--set', 'tab=1', '--tap', $scan, '--wait', '1500', '--tap', $row, '--wait', '2000', '--tap', $heart, '--shot-delay', '9')
Copy-Item "$s\d.settings" "$s\e.settings"
Copy-Item "$s\d.settings" "$s\f.settings"
Shot 'heart-after-restart' @('--settings', "$s\e.settings", '--shot-delay', '4')
Shot 'straps-bound'        @('--settings', "$s\f.settings", '--set', 'tab=1', '--tap', $bind, '--wait', '800', '--tap', $scan2, '--shot-delay', '5')

Add-Type -AssemblyName System.Drawing
foreach ($bmp in Get-ChildItem "$s\*.bmp" | Where-Object { $_.BaseName -match '^(heart|straps)-' })
{
    $b = [System.Drawing.Bitmap]::FromFile($bmp.FullName)
    $b.Save((Join-Path $root "$d\$($bmp.BaseName).png"), [System.Drawing.Imaging.ImageFormat]::Png)
    $b.Dispose()
}
Get-ChildItem $d
