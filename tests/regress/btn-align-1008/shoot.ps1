<#
.SYNOPSIS
    One portrait shot of samples/calculatortheme per variant, with the
    accessibility tree beside it (exact button boxes in dp), into
    build\calctheme-shots\align-<variant>.png/.txt. The previews must be
    built (tests\apps-calculatortheme\shots.ps1 builds them).

    .\tests\regress\btn-align-1008\shoot.ps1 [-Variants material2,material]
#>
param([string[]] $Variants = @('material', 'simple', 'material2', 'fluent', 'cupertino', 'materialyou'))

$ErrorActionPreference = 'Continue'   # the preview logs to stderr
$root = (Resolve-Path (Join-Path $PSScriptRoot '..\..\..')).Path
$out = Join-Path $root 'build\calctheme-shots'
New-Item -ItemType Directory -Force $out | Out-Null

foreach ($v in $Variants) {
    $exe = Join-Path $root "build\arm64-v8a-calculatortheme-$v\dil-preview\bin\dil-preview.exe"
    if (-not (Test-Path $exe)) { Write-Host "$v`: no preview"; continue }
    $bmp = Join-Path $out "align-$v.bmp"
    $txt = Join-Path $out "align-$v.txt"
    & $exe --no-watch --no-font-pull --zoom 0.4 --shot $bmp --dump-a11y $txt 2>&1 | Out-Null
    if (Test-Path $bmp) {
        $png = [IO.Path]::ChangeExtension($bmp, '.png')
        Add-Type -AssemblyName System.Drawing
        $img = [Drawing.Image]::FromFile($bmp); $img.Save($png, [Drawing.Imaging.ImageFormat]::Png); $img.Dispose()
        Remove-Item $bmp
        Write-Host "align-$v.png + .txt"
    } else {
        Write-Host "$v`: no shot"
    }
}
