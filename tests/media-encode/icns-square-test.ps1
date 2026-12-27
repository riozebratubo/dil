<#
.SYNOPSIS
    dilc --png-to-icns (dil/compiler/dil_pack.cpp) given a picture that is not
    square: every entry of the .icns is a square PNG of the size its type
    names. A 512 x 300 source was put in as it was for the 512 entry (dilc
    review 2026-10-28b), where every other entry is fitted on its square.

.EXAMPLE
    .\tests\media-encode\icns-square-test.ps1
#>
[CmdletBinding()]
param([switch] $Quiet, [string] $Dilc = 'build\dilc\bin\dilc.exe')

$ErrorActionPreference = 'Stop'
$root = Split-Path (Split-Path $PSScriptRoot -Parent) -Parent
$dilc = if ([IO.Path]::IsPathRooted($Dilc)) { $Dilc } else { Join-Path $root $Dilc }
if (-not (Test-Path $dilc)) { throw "no dilc at $dilc; build first" }
$work = Join-Path $root 'build\icns-square-test'
New-Item -ItemType Directory -Force $work | Out-Null

# The source: 512 x 300, an opaque band across a transparent picture.
Add-Type -AssemblyName System.Drawing
$png = Join-Path $work 'wide.png'
$bmp = New-Object System.Drawing.Bitmap 512, 300
try {
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    $g.FillRectangle([System.Drawing.Brushes]::OrangeRed, 0, 100, 512, 100)
    $g.Dispose()
    $bmp.Save($png, [System.Drawing.Imaging.ImageFormat]::Png)
} finally { $bmp.Dispose() }

$icns = Join-Path $work 'wide.icns'
& $dilc --png-to-icns $png $icns
if ($LASTEXITCODE -ne 0) { throw "dilc --png-to-icns failed" }

# ic04 and ic05 (16 and 32 px) are not PNGs: "ARGB" and the packed channels, as
# iconutil writes them (macOS draws a PNG there as noise).
$sizes = @{ ic07 = 128; ic08 = 256; ic09 = 512; ic10 = 1024
            ic11 = 32; ic12 = 64; ic13 = 256; ic14 = 512 }
$argb = @('ic04', 'ic05')
$b = [IO.File]::ReadAllBytes($icns)
function BE32([byte[]] $a, [int] $at) { ([uint32]$a[$at] -shl 24) -bor ([uint32]$a[$at + 1] -shl 16) -bor ([uint32]$a[$at + 2] -shl 8) -bor [uint32]$a[$at + 3] }

$failed = @()
if ([Text.Encoding]::ASCII.GetString($b, 0, 4) -ne 'icns' -or (BE32 $b 4) -ne $b.Length) { $failed += 'not an icns of its own length' }
$at = 8
$seen = 0
while ($at + 8 -le $b.Length) {
    $type = [Text.Encoding]::ASCII.GetString($b, $at, 4)
    $len  = [int](BE32 $b ($at + 4))
    $w = BE32 $b ($at + 8 + 16)
    $h = BE32 $b ($at + 8 + 20)
    if ($argb -contains $type) {
        if ([Text.Encoding]::ASCII.GetString($b, $at + 8, 4) -ne 'ARGB') { $failed += "$type is not ARGB" }
        $seen++
        $at += $len
        continue
    }
    if (-not $sizes.ContainsKey($type)) { $failed += "an entry of type $type" }
    elseif ($w -ne $sizes[$type] -or $h -ne $sizes[$type]) { $failed += "$type is $w x $h, not $($sizes[$type]) square" }
    $seen++
    $at += $len
}
# 512 px: every size up to 512, and the small ones; 1024 is never made larger.
if ($seen -ne 9) { $failed += "$seen entries, not 9" }

if ($failed) {
    $failed | ForEach-Object { Write-Host "FAIL  $_" -ForegroundColor Red }
    exit 1
}
if (-not $Quiet) { Write-Host "PASS  every entry of a 512 x 300 picture's icns is square ($seen entries)" -ForegroundColor Green }
exit 0
