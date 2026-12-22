<#
.SYNOPSIS
    Preview screenshots of the Cupertino style (samples/cupertino), light and
    dark and the gallery scrolled through, into tools\cupertino\shots as PNGs.

    Build first:
        .\build.ps1 samples\cupertino
        .\tools\preview.ps1 -Project samples\cupertino -BuildOnly -NoFont
#>
$root = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$out  = Join-Path $PSScriptRoot 'shots'
New-Item -ItemType Directory -Force $out | Out-Null
$pv = Join-Path $root 'build\arm64-v8a-cupertino\dil-preview\bin\dil-preview.exe'
$common = @('--no-panel', '--no-watch', '--no-font-pull', '--zoom', '0.4', '--frames', '12')
$shots = @(
    @{ name = 'pv-light'; args = @('CupertinoGallery') },
    @{ name = 'pv-dark';  args = @('CupertinoGallery', '--dark') }
)
foreach ($s in 0, 900, 1800) {
    $shots += @{ name = "pv-g$s"; args = @('ControlsGallery', '--scroll', "gallery=$s") }
}
foreach ($s in $shots) {
    $bmp = Join-Path $out "$($s.name).bmp"
    Remove-Item $bmp -ErrorAction SilentlyContinue
    & $pv @($s.args + $common + @('--shot', $bmp)) | Out-Null
    if (Test-Path $bmp) {
        python -c "from PIL import Image; import sys; Image.open(sys.argv[1]).save(sys.argv[2])" $bmp ([IO.Path]::ChangeExtension($bmp, 'png'))
        "shot  $($s.name)"
    } else { "NO SHOT  $($s.name)" }
}
