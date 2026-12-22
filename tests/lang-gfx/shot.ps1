<#
.SYNOPSIS
    shoots the samples\gfx gallery with Direct3D 11 and OpenGL, scrolled
    to a section, and compares the two.

.DESCRIPTION
    Builds the preview (unless -NoBuild), takes build\gfx-<Name>.bmp (D3D11) and
    build\gfx-<Name>-gl.bmp (GL) at --zoom 0.5 with `--set scroll=<Scroll>`,
    writes build\gfx-<Name>.png (the D3D11 shot, cropped to -Crop if given), and
    prints the largest per-channel difference between the two backends.

.EXAMPLE
    .\tests\lang-gfx\shot.ps1 -Name g3 -Scroll 700
#>
[CmdletBinding()]
param(
    [Parameter(Mandatory)] [string] $Name,
    [double] $Scroll = 0,
    [switch] $NoBuild,
    [string] $Crop = '',          # "x0,y0,x1,y1" in shot pixels
    [string[]] $Extra = @()       # more dil-preview options
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
Set-Location $root

if (-not $NoBuild) {
    $cmakeDir = Get-ChildItem "$env:LOCALAPPDATA\Android\Sdk\cmake" -Directory |
        Sort-Object { [version]($_.Name -replace '[^0-9.].*$', '') } | Select-Object -Last 1 -ExpandProperty FullName
    $o = & "$cmakeDir\bin\cmake.exe" --build build\arm64-v8a-gfx --target preview 2>&1 | Out-String
    if ($LASTEXITCODE) {
        ($o -split "`n" | Where-Object { $_ -match 'error [A-Z]+[0-9A-F]+:|FAILED:' } | ForEach-Object { if ($_.Length -gt 300) { $_.Substring(0, 300) } else { $_ } } | Select-Object -First 30) -join "`n"
        throw 'preview build failed'
    }
}

$exe = Join-Path $root 'build\arm64-v8a-gfx\dil-preview\bin\dil-preview.exe'
$d3d = Join-Path $root "build\gfx-$Name.bmp"
$gl  = Join-Path $root "build\gfx-$Name-gl.bmp"
$common = @('--no-font-pull', '--zoom', '0.5', '--set', "scroll=$Scroll", '--frames', '30', '--frame-time', '16ms') + $Extra
& $exe @common --shot $d3d | Out-Null
& $exe @common --renderer gl --shot $gl | Out-Null

$py = @"
from PIL import Image, ImageChops
a = Image.open(r'$d3d').convert('RGB'); b = Image.open(r'$gl').convert('RGB')
d = ImageChops.difference(a, b)
print('D3D11 vs GL: differing box', d.getbbox(), 'largest channel difference', max(e[1] for e in d.getextrema()))
crop = '$Crop'
if crop:
    a = a.crop(tuple(int(v) for v in crop.split(',')))
a.save(r'$root\build\gfx-$Name.png')
"@
python -c $py
