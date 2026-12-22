<#
.SYNOPSIS
    Builds and runs the check on DIL's JPEG decoder.

.DESCRIPTION
    Makes four pictures with System.Drawing and saves each twice: once as a
    .jpg, and once as the raw RGBA of that same .jpg decoded by Windows. DIL's
    decoder then has to agree with Windows' about the file both of them read --
    which is the only fair comparison for a lossy format, since the original
    bitmap is not what either of them is decoding.

    Also checks the shrink-on-decode path and that truncated or corrupted files
    are refused rather than read past.

    Scratch output goes to build\jpeg-test.

.EXAMPLE
    .\tests\runtime-visuals\jpeg-test.ps1
#>
[CmdletBinding()]
param([switch] $Quiet)

$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$here = $PSScriptRoot
$work = Join-Path $root 'build\jpeg-test'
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

# A smooth gradient: the easy case, and the one where a wrong inverse transform
# shows up as banding.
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
$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs = & $vswhere -latest -products * -property installationPath
$vcvars = Join-Path $vs 'VC\Auxiliary\Build\vcvars64.bat'

$exe  = Join-Path $work 'jpeg-test.exe'
$srcs = @((Join-Path $here 'jpeg-test.cpp'), (Join-Path $root 'dil\runtime\dil_jpeg.cpp'))
$cl = "cl /nologo /std:c++17 /EHsc /W4 /WX /O2 /D_CRT_SECURE_NO_WARNINGS /I$root " +
      ($srcs -join ' ') + " /Fe$exe /Fo$work\ /link /INCREMENTAL:NO"

$bat = Join-Path $work 'build.bat'
Set-Content -Path $bat -Encoding ASCII -Value @('@echo off', "call `"$vcvars`" >nul 2>&1", $cl)
$out = & cmd /c $bat 2>&1
if ($LASTEXITCODE -ne 0) {
    $out | ForEach-Object { "$_" }
    throw 'the test did not build'
}
if (-not $Quiet) { "built $exe" }

& $exe $work 2>&1 | ForEach-Object { "$_" }
exit $LASTEXITCODE
