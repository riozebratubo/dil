<#
.SYNOPSIS
    Builds and runs the check on DIL's AVIF decoder (dil_avif.cpp over dav1d).

.DESCRIPTION
    Downloads, once, a set of the AOM's AVIF conformance files
    (github.com/AOMediaCodec/av1-avif, testFiles/) into build\avif-conformance;
    make-avifs.py writes more with Pillow and the references for all of them;
    CMake builds dav1d the way an app's build does, and the test; the test
    compares. Scratch output goes to build\avif-test.

.EXAMPLE
    .\tests\media-image-formats\avif-test.ps1
#>
[CmdletBinding()]
param(
    [switch] $Quiet,
    # Also mutation-fuzz the AVIF path (avif-fuzz.cpp, under ASan) this many
    # times a seed, over the smaller of the files.
    [int] $Fuzz = 0
)

$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$here = $PSScriptRoot
$work = Join-Path $root 'build\avif-test'
$conf = Join-Path $root 'build\avif-conformance'
New-Item -ItemType Directory -Force -Path $work, $conf | Out-Null

$base = 'https://raw.githubusercontent.com/AOMediaCodec/av1-avif/main/testFiles'
$files = @(
    'Link-U/fox.profile0.8bpc.yuv420.avif', 'Link-U/fox.profile0.10bpc.yuv420.avif',
    'Link-U/fox.profile0.10bpc.yuv420.monochrome.odd-width.odd-height.avif',
    'Link-U/fox.profile1.10bpc.yuv444.odd-width.avif', 'Link-U/fox.profile2.12bpc.yuv422.avif',
    'Link-U/fox.profile2.12bpc.yuv420.odd-height.avif', 'Link-U/fox.profile2.8bpc.yuv422.odd-width.odd-height.avif',
    'Link-U/kimono.avif', 'Link-U/kimono.png', 'Link-U/kimono.crop.avif', 'Link-U/kimono.crop.png',
    'Link-U/kimono.mirror-horizontal.avif', 'Link-U/kimono.mirror-horizontal.png',
    'Link-U/kimono.mirror-vertical.avif', 'Link-U/kimono.mirror-vertical.png',
    'Link-U/kimono.rotate90.avif', 'Link-U/kimono.rotate90.png',
    'Link-U/kimono.rotate270.avif', 'Link-U/kimono.rotate270.png',
    'Link-U/kimono.mirror-vertical.rotate270.avif', 'Link-U/kimono.mirror-vertical.rotate270.png',
    'Link-U/kimono.mirror-vertical.rotate270.crop.avif',
    'Microsoft/Chimera_8bit_cropped_480x256.avif', 'Microsoft/Monochrome.avif', 'Microsoft/Ronda_rotate90.avif',
    'Microsoft/Summer_in_Tomsk_720p_5x4_grid.avif', 'Microsoft/Tomsk_with_thumbnails.avif',
    'Microsoft/bbb_alpha_inverted.avif', 'Microsoft/still_picture.avif',
    'Microsoft/reduced_still_picture_header.avif', 'Microsoft/Mexico_YUV444.avif',
    'Microsoft/Chimera_10bit_cropped_to_1920x1008.avif',
    'Netflix/avis/alpha_video.avif', 'Netflix/avis/Chimera-AV1-10bit-480x270.avif',
    'Netflix/avif/hdr_cosmos07296_cicp9-16-9_yuv420_limited_qp40.avif',
    'Netflix/avif/sdr_cosmos07296_cicp1-13-6_yuv420_limited_qp40.avif',
    'Netflix/avif/sdr_cosmos01000_cicp1-13-0_lossless.avif',
    'Xiph/abandoned_filmgrain.avif')
foreach ($f in $files) {
    $dst = Join-Path $conf (Split-Path -Leaf $f)
    if (-not (Test-Path $dst)) {
        Invoke-WebRequest -Uri "$base/$f" -OutFile $dst -UseBasicParsing
    }
}

$made = & py (Join-Path $here 'make-avifs.py') $work $conf
if ($LASTEXITCODE -ne 0) { $made | ForEach-Object { "$_" }; throw 'could not make the AVIFs' }
if (-not $Quiet) { $made | ForEach-Object { "$_" } }

$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs      = & $vswhere -latest -products * -property installationPath
$cmake   = Join-Path $vs 'Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe'
if (-not (Test-Path $cmake)) { throw "no cmake at $cmake" }

$bin = Join-Path $work 'cmake'
& $cmake -S (Join-Path $here 'avif-test') -B $bin -A x64 2>&1 | ForEach-Object { if (-not $Quiet) { "$_" } }
if ($LASTEXITCODE -ne 0) { throw 'the test did not configure' }
$out = & $cmake --build $bin --config Release -- /m 2>&1
if ($LASTEXITCODE -ne 0) { $out | ForEach-Object { "$_" }; throw 'the test did not build' }

& (Join-Path $bin 'Release\avif-test.exe') $work 2>&1 | ForEach-Object { "$_" }
$code = $LASTEXITCODE
if ($Fuzz -gt 0) {
    $vcvars = Join-Path $vs 'VC\Auxiliary\Build\vcvars64.bat'
    $asanDir = Split-Path (& cmd /c "call `"$vcvars`" >nul 2>&1 && where cl" | Select-Object -First 1)
    $env:PATH = "$asanDir;$env:PATH"
    $seeds = Get-ChildItem $work -Filter '*.avif' | Where-Object { $_.Length -lt 120000 -and $_.Name -notmatch '_vs_png' } |
        ForEach-Object { $_.FullName }
    & (Join-Path $bin 'Release\avif-fuzz.exe') $Fuzz @seeds 2>&1 | Select-Object -Last 3 | ForEach-Object { "$_" }
    if ($LASTEXITCODE -ne 0) { $code = $LASTEXITCODE }
}
exit $code
