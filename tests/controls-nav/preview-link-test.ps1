<#
.SYNOPSIS
    Dil-preview --link opens a route's page. Runs the links
    sample's preview twice -- with --link dillinks://item/5 and without -- and
    checks that the stack's area differs (the item page is up in the first),
    and that the preview said it opened the link. Builds the preview the first
    time (slow); -NoBuild reuses it.
#>
param([switch] $NoBuild, [switch] $Quiet)
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$out  = Join-Path $root 'build\dil-nav\preview-link'
New-Item -ItemType Directory -Force -Path $out | Out-Null
$prev = Join-Path $root 'tools\preview.ps1'
$nb = @(); if ($NoBuild) { $nb = @('-NoBuild') }

$ErrorActionPreference = 'Continue'
$with = & powershell -NoProfile -ExecutionPolicy Bypass -File $prev -Project (Join-Path $root 'samples\links') -NoFont @nb --link 'dillinks://item/5' --frames 30 --shot (Join-Path $out 'with.bmp') 2>&1
$without = & powershell -NoProfile -ExecutionPolicy Bypass -File $prev -Project (Join-Path $root 'samples\links') -NoFont -NoBuild --frames 30 --shot (Join-Path $out 'without.bmp') 2>&1
$ErrorActionPreference = 'Stop'

$py = @"
import sys
from PIL import Image
a = Image.open(sys.argv[1]).convert('RGB'); b = Image.open(sys.argv[2]).convert('RGB')
w, h = a.size
box = (0, int(h * 0.15), w, int(h * 0.30))
print('differs' if a.crop(box).tobytes() != b.crop(box).tobytes() else 'same')
"@
$script = Join-Path $out 'cmp.py'
Set-Content -Path $script -Value $py -Encoding UTF8
$cmp = & python $script (Join-Path $out 'with.bmp') (Join-Path $out 'without.bmp')
$said = ($with | Out-String).Contains('inbound: link dillinks://item/5')
$ok = ($cmp -eq 'differs') -and $said
if (-not $Quiet -or -not $ok) { "link seen: $said; stack area: $cmp" }
if ($ok) { 'preview-link-test: passed'; exit 0 } else { 'preview-link-test: FAILED'; exit 1 }
