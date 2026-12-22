# Builds and runs jpeg_dtest.cpp, the port of
# jpeg-test.ps1 onto dil/test: same four pictures (System.Drawing writes each
# twice, once as .jpg and once as Windows' own decode of that .jpg, the
# reference), the same shrink-on-decode sweep and the same truncation and
# corruption checks, now DIL_TEST/DIL_TEST_ROWS cases with dil/test's own
# runner instead of one hand-rolled tally. jpeg-test.ps1 stays as it was.
#
#   tests\runtime-visuals\jpeg-dtest.ps1 [-Quiet]
#
# Scratch output goes to build\jpeg-dtest.
[CmdletBinding()]
param([switch] $Quiet)

$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$here = $PSScriptRoot
$work = Join-Path $root 'build\jpeg-dtest'
New-Item -ItemType Directory -Force -Path $work | Out-Null

Add-Type -AssemblyName System.Drawing

function Save-Pair([System.Drawing.Bitmap] $bmp, [string] $name, [long] $quality) {
    $jpg = Join-Path $work "$name.jpg"

    $codec = [System.Drawing.Imaging.ImageCodecInfo]::GetImageEncoders() |
             Where-Object { $_.MimeType -eq 'image/jpeg' }
    $params = New-Object System.Drawing.Imaging.EncoderParameters 1
    $params.Param[0] = New-Object System.Drawing.Imaging.EncoderParameter(
        [System.Drawing.Imaging.Encoder]::Quality, $quality)
    $bmp.Save($jpg, $codec, $params)
    $params.Dispose()

    # The reference: that same JPEG, decoded by Windows, as raw RGBA.
    $back = [System.Drawing.Bitmap]::FromFile($jpg)
    $rect = New-Object System.Drawing.Rectangle 0, 0, $back.Width, $back.Height
    $data = $back.LockBits($rect, [System.Drawing.Imaging.ImageLockMode]::ReadOnly,
                           [System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
    $bytes = New-Object byte[] ($back.Width * $back.Height * 4)
    for ($y = 0; $y -lt $back.Height; $y++) {
        $src = [IntPtr]::Add($data.Scan0, $y * $data.Stride)
        [System.Runtime.InteropServices.Marshal]::Copy($src, $bytes, $y * $back.Width * 4,
                                                       $back.Width * 4)
    }
    $back.UnlockBits($data)
    # BGRA from Windows, RGBA for DIL.
    for ($i = 0; $i -lt $bytes.Length; $i += 4) {
        $b = $bytes[$i]; $bytes[$i] = $bytes[$i + 2]; $bytes[$i + 2] = $b
    }
    [System.IO.File]::WriteAllBytes((Join-Path $work "$name.rgba"), $bytes)
    $back.Dispose()
}

# A smooth gradient: the easy case, and the one where a wrong inverse
# transform shows up as banding.
$b = New-Object System.Drawing.Bitmap 160, 120
for ($y = 0; $y -lt 120; $y++) {
    for ($x = 0; $x -lt 160; $x++) {
        $b.SetPixel($x, $y, [System.Drawing.Color]::FromArgb(255, [int]($x * 255 / 159),
                                                             [int]($y * 255 / 119), 128))
    }
}
Save-Pair $b 'gradient' 92
$b.Dispose()

# Hard edges and saturated colour: where chroma subsampling and ringing show.
$b = New-Object System.Drawing.Bitmap 128, 128
$g = [System.Drawing.Graphics]::FromImage($b)
$g.Clear([System.Drawing.Color]::White)
$g.FillRectangle([System.Drawing.Brushes]::Red, 8, 8, 48, 48)
$g.FillRectangle([System.Drawing.Brushes]::Blue, 64, 8, 48, 48)
$g.FillEllipse([System.Drawing.Brushes]::Black, 16, 70, 90, 44)
$g.DrawLine((New-Object System.Drawing.Pen([System.Drawing.Color]::Lime, 3)), 0, 0, 127, 127)
$g.Dispose()
Save-Pair $b 'sharp' 85
$b.Dispose()

# Wide and short, so the width is not a multiple of an MCU: the padding path.
$b = New-Object System.Drawing.Bitmap 240, 80
for ($y = 0; $y -lt 80; $y++) {
    for ($x = 0; $x -lt 240; $x++) {
        $v = [int](128 + 127 * [Math]::Sin(($x + $y) * 0.08))
        $b.SetPixel($x, $y, [System.Drawing.Color]::FromArgb(255, $v, 255 - $v,
                                                             [int]($x * 255 / 239)))
    }
}
Save-Pair $b 'photo' 90
$b.Dispose()

# One component: a greyscale JPEG takes the non-interleaved path.
$b = New-Object System.Drawing.Bitmap 100, 100
for ($y = 0; $y -lt 100; $y++) {
    for ($x = 0; $x -lt 100; $x++) {
        $v = [int](($x * 2 + $y * 3) % 256)
        $b.SetPixel($x, $y, [System.Drawing.Color]::FromArgb(255, $v, $v, $v))
    }
}
Save-Pair $b 'grey' 95
$b.Dispose()

if (-not $Quiet) { "made the pictures in $work" }

# ---------------------------------------------------------------------------
# Build and run
# ---------------------------------------------------------------------------
$exe = Join-Path $work 'jpeg_dtest.exe'

$dtest = @('dil_test', 'dil_test_loop', 'dil_test_main', 'dil_test_host') |
    ForEach-Object { Join-Path $root "dil\test\$_.cpp" }

$srcs = @((Join-Path $here 'jpeg_dtest.cpp'), (Join-Path $root 'dil\runtime\dil_jpeg.cpp'),
          (Join-Path $root 'dil\runtime\dil_log.cpp'), (Join-Path $root 'dil\runtime\dil_after.cpp')) + $dtest

$cl = "cl /nologo /MP /std:c++17 /EHsc /W3 /O2 /D_CRT_SECURE_NO_WARNINGS /I$root " +
      ($srcs -join ' ') + " /Fe$exe /Fo$work\ /link /INCREMENTAL:NO"

. (Join-Path $root 'tests\harness\dil-cl.ps1')   # Invoke-DilCl, Get-DilControls: the runtime's objects are shared
$out = Invoke-DilCl $cl -Work $work
if ($LASTEXITCODE -ne 0) {
    $out | ForEach-Object { "$_" }
    throw 'the test did not build'
}
$ours = $out | Where-Object { "$_" -match 'warning' -and "$_" -notmatch 'third_party' }
if ($ours) { $ours | ForEach-Object { "$_" } }
if (-not $Quiet) { "built $exe" }

# Run from $work, where Save-Pair wrote the pictures.
Push-Location $work
& $exe 2>&1 | ForEach-Object { "$_" }
$code = $LASTEXITCODE
Pop-Location
exit $code
