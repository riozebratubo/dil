<#
.SYNOPSIS
    Screenshots of the same apps from two DIL trees, compared byte for byte:
    the check that a renderer change draws what the tree before it drew.

.DESCRIPTION
    Each app in -Apps must be built in both trees (out\<app>-win64\). Every
    app is run with --shot in each mode -- d3d11, d3d11 with whole frames
    (DIL_PARTIAL=0), WARP, and OpenGL when the app was built with -OpenGL --
    and each extra argument set in -Cases (clicks, say). One line per picture:
    same, or how many pixels differ and by how much at most.

.EXAMPLE
    tools\windows\ab-shots.ps1 -Base D:\work\dil-before -Apps gfx,effects
    tools\windows\ab-shots.ps1 -Base D:\work\dil-before -Apps demo -Cases '', '--click 300,200'
#>
param(
    [Parameter(Mandatory)] [string] $Base,
    [string] $New = '',
    [Parameter(Mandatory)] [string[]] $Apps,
    [string[]] $Cases = @(''),
    [string[]] $Modes = @('d3d11', 'whole', 'warp', 'gl'),
    [int] $Frames = 40,
    [string] $Out = 'build\ab-shots',
    [int] $TimeoutSeconds = 40
)

$ErrorActionPreference = 'Continue'
$root = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
if (-not $New) { $New = $root }
$Out = if ([IO.Path]::IsPathRooted($Out)) { $Out } else { Join-Path $root $Out }
New-Item -ItemType Directory -Force -Path $Out | Out-Null
$Apps = @($Apps | ForEach-Object { $_ -split ',' } | Where-Object { $_ })

function Shot([string] $tree, [string] $app, [string] $mode, [string] $case, [string] $bmp) {
    $exe = Get-ChildItem (Join-Path $tree "out\$app-win64") -Filter '*.exe' -ErrorAction SilentlyContinue | Select-Object -First 1
    if (-not $exe) { return $false }
    Remove-Item $bmp -ErrorAction SilentlyContinue
    $a = @('--shot', $bmp, '--shot-frames', $Frames)
    if ($mode -eq 'gl') { $a += @('--renderer', 'gl') }
    if ($mode -eq 'warp') { $a += '--warp' }
    if ($case) { $a += $case.Split(' ') }
    if ($mode -eq 'whole') { $env:DIL_PARTIAL = '0' } else { Remove-Item Env:DIL_PARTIAL -ErrorAction SilentlyContinue }
    $p = Start-Process -FilePath $exe.FullName -ArgumentList $a -PassThru
    if (-not $p.WaitForExit($TimeoutSeconds * 1000)) { $p.Kill(); $p.WaitForExit() }
    Remove-Item Env:DIL_PARTIAL -ErrorAction SilentlyContinue
    return (Test-Path $bmp)
}

$bad = 0
foreach ($app in $Apps) {
    $n = 0
    foreach ($case in $Cases) {
        foreach ($mode in $Modes) {
            $tag = "$app-$mode-$n"
            $a = Join-Path $Out "$tag-base.bmp"
            $b = Join-Path $Out "$tag-new.bmp"
            $okA = Shot $Base $app $mode $case $a
            $okB = Shot $New $app $mode $case $b
            if (-not $okA -or -not $okB) {
                '{0,-34} NO SHOT (base {1}, new {2})  {3}' -f $tag, $okA, $okB, $case
                ++$bad
                continue
            }
            if ((Get-FileHash $a).Hash -eq (Get-FileHash $b).Hash) {
                '{0,-34} same  {1}' -f $tag, $case
                continue
            }
            $d = python -c "import sys; from PIL import Image, ImageChops; a=Image.open(sys.argv[1]).convert('RGB'); b=Image.open(sys.argv[2]).convert('RGB'); print('size %s vs %s' % (a.size, b.size)) if a.size != b.size else print('%d px differ, most %d, box %s' % (ImageChops.difference(a, b).convert('L').point(lambda v: 255 if v else 0).histogram()[255], max(m[1] for m in ImageChops.difference(a, b).getextrema()), ImageChops.difference(a, b).getbbox()))" $a $b
            '{0,-34} DIFFERENT: {1}  {2}' -f $tag, $d, $case
            ++$bad
        }
        ++$n
    }
}
"$bad picture(s) differ or are missing; pictures in $Out"
exit $bad
