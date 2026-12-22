# Crops one taskbar button out of every shots\*.png from taskbar-drive.ps1
# and stacks them, enlarged, into shots\strip.png (each row labelled).
# Usage: powershell -File crop-bars.ps1 -X 1505 -W 130   (px in the capture)
param([int]$X = 1505, [int]$W = 130, [int]$Scale = 3)
Add-Type -AssemblyName System.Drawing
$dir   = Join-Path $PSScriptRoot 'shots'
$files = Get-ChildItem $dir -Filter '*.png' | Where-Object { $_.Name -match '^\d+-' } | Sort-Object Name
$first = [System.Drawing.Image]::FromFile($files[0].FullName)
$H = $first.Height; $first.Dispose()
$label = 150
$out = New-Object System.Drawing.Bitmap ($label + $W * $Scale), ($H * $Scale * $files.Count)
$g = [System.Drawing.Graphics]::FromImage($out)
$g.InterpolationMode = 'NearestNeighbor'
$g.Clear([System.Drawing.Color]::White)
$font = New-Object System.Drawing.Font 'Segoe UI', 11
$i = 0
foreach ($f in $files) {
    $img = [System.Drawing.Image]::FromFile($f.FullName)
    $dst = New-Object System.Drawing.Rectangle $label, ($i * $H * $Scale), ($W * $Scale), ($H * $Scale)
    $src = New-Object System.Drawing.Rectangle $X, 0, $W, $H
    $g.DrawImage($img, $dst, $src, [System.Drawing.GraphicsUnit]::Pixel)
    $g.DrawString($f.BaseName, $font, [System.Drawing.Brushes]::Black, 4, ($i * $H * $Scale + 10))
    $img.Dispose()
    $i++
}
$out.Save((Join-Path $dir 'strip.png'), [System.Drawing.Imaging.ImageFormat]::Png)
$g.Dispose(); $out.Dispose()
"wrote $(Join-Path $dir 'strip.png')"
