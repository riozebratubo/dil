<#
.SYNOPSIS
    Finds the bounding box of a solid colour in a device screenshot, so DIL
    layout can be checked against what it claims rather than by eye.

.EXAMPLE
    .\tools\probe-screenshot.ps1 -Png shot.png -Hex 7a5af0 -Scale 2.8125
    .\tools\probe-screenshot.ps1 -Png shot.png -Hex 7a5af0 -Scale 2.8125 -Region 0,0,1220,400

.NOTES
    -Region restricts the search to x0,y0,x1,y1 in device pixels (x1/y1
    exclusive). Needed whenever one colour is used by more than one element --
    a DIL accent bound into several places, say -- since the bounding box of
    all of them would span the lot. Reported dp coordinates stay relative to
    the whole screen, not the region.
#>
[CmdletBinding()]
param(
    [Parameter(Mandatory)] [string] $Png,
    [Parameter(Mandatory)] [string] $Hex,      # rrggbb of the region to find
    [double] $Scale     = 1.0,                 # device px per dp
    [int]    $Tolerance = 12,
    [int[]]  $Region    = @()                  # x0,y0,x1,y1 in device px
)

$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing

$want = [Convert]::ToInt32($Hex, 16)
$wr = ($want -shr 16) -band 0xFF
$wg = ($want -shr 8)  -band 0xFF
$wb =  $want          -band 0xFF

$bmp = [System.Drawing.Bitmap]::FromFile((Resolve-Path $Png))
try {
    $rect = New-Object System.Drawing.Rectangle 0, 0, $bmp.Width, $bmp.Height
    $data = $bmp.LockBits($rect, [System.Drawing.Imaging.ImageLockMode]::ReadOnly,
                          [System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
    $bytes = New-Object byte[] ($data.Stride * $bmp.Height)
    [System.Runtime.InteropServices.Marshal]::Copy($data.Scan0, $bytes, 0, $bytes.Length)
    $bmp.UnlockBits($data)

    $x0 = 0; $y0 = 0; $x1 = $bmp.Width; $y1 = $bmp.Height
    if ($Region.Count -eq 4) {
        $x0 = [Math]::Max(0, $Region[0]); $y0 = [Math]::Max(0, $Region[1])
        $x1 = [Math]::Min($bmp.Width, $Region[2]); $y1 = [Math]::Min($bmp.Height, $Region[3])
    } elseif ($Region.Count -ne 0) {
        throw '-Region takes exactly four numbers: x0,y0,x1,y1'
    }

    $minX = [int]::MaxValue; $minY = [int]::MaxValue; $maxX = -1; $maxY = -1; $n = 0
    for ($y = $y0; $y -lt $y1; $y++) {
        $row = $y * $data.Stride
        for ($x = $x0; $x -lt $x1; $x++) {
            $i = $row + $x * 4
            if ([Math]::Abs($bytes[$i + 2] - $wr) -le $Tolerance -and
                [Math]::Abs($bytes[$i + 1] - $wg) -le $Tolerance -and
                [Math]::Abs($bytes[$i]     - $wb) -le $Tolerance) {
                if ($x -lt $minX) { $minX = $x }
                if ($x -gt $maxX) { $maxX = $x }
                if ($y -lt $minY) { $minY = $y }
                if ($y -gt $maxY) { $maxY = $y }
                $n++
            }
        }
    }

    $where = if ($Region.Count -eq 4) { " in region $($Region -join ',')" } else { '' }
    if ($maxX -lt 0) { "#$Hex : not found$where in $Png ($($bmp.Width)x$($bmp.Height))"; return }

    $w = $maxX - $minX + 1
    $h = $maxY - $minY + 1
    "image    {0} x {1}" -f $bmp.Width, $bmp.Height
    "#$Hex    $n px$where"
    "device   x=[{0}..{1}] y=[{2}..{3}]  {4} x {5}" -f $minX, $maxX, $minY, $maxY, $w, $h
    if ($Scale -gt 0) {
        "dp       x={0:N1} y={1:N1}  {2:N1} x {3:N1}   (scale {4})" -f `
            ($minX / $Scale), ($minY / $Scale), ($w / $Scale), ($h / $Scale), $Scale
        "gap-right {0:N1} dp   gap-bottom {1:N1} dp" -f `
            (($bmp.Width - 1 - $maxX) / $Scale), (($bmp.Height - 1 - $maxY) / $Scale)
    }
} finally {
    $bmp.Dispose()
}
