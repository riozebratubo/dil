<#
.SYNOPSIS
    The sample apps' pages drawn by the software renderer and by OpenGL, and how
    far apart the two sets of pictures are.

.DESCRIPTION
    Builds tests\soft-render twice -- build\soft-shots-soft with -DDIL_SOFT=ON,
    build\soft-shots-gl without -- runs both, and compares their shots\ with
    compare.py; build\soft-shots-diff gets a picture of each pair (OpenGL, the
    software renderer, and what differs in red).

    The two are not the same to the pixel: an anti-aliased edge is worked out
    differently. A page is a difference worth looking at past a fraction of a
    percent of its pixels. Known ones: a ShaderEffect (the software renderer
    runs none, and draws its source), and a picture drawn with mipmaps.

    -Strict fails when a page has more than 2% of its pixels apart.

.EXAMPLE
    .\tests\soft-render\soft-shots.ps1
    .\tests\soft-render\soft-shots.ps1 -SoftOnly     # no OpenGL build: only draw the pages
#>
param(
    [switch] $SoftOnly,
    [switch] $Strict
)
$ErrorActionPreference = 'Stop'

$root    = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs      = & $vswhere -latest -products * -property installationPath
$cmake   = Join-Path $vs 'Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe'

$ErrorActionPreference = 'Continue'

function Build-Shots([string] $name, [string[]] $more) {
    $work = Join-Path $root "build\$name"
    $cfg  = & $cmake -S $PSScriptRoot -B $work -A x64 -DDIL_PREBUILT_DILC=ON @more 2>&1
    if ($LASTEXITCODE -ne 0) { $cfg | ForEach-Object { "$_" }; throw "soft-shots.ps1: configuring $name failed" }
    $out = & $cmake --build $work --config Release --parallel -- /nologo /verbosity:minimal 2>&1
    if ($LASTEXITCODE -ne 0) {
        $out | Where-Object { "$_" -match 'error C|error LNK|fatal error|error MSB' } | Select-Object -First 40 | ForEach-Object { "$_" }
        throw "soft-shots.ps1: building $name failed"
    }
    Push-Location $PSScriptRoot
    try {
        # To the host, not the pipeline: what the function returns is the directory alone.
        & (Join-Path $work 'Release\soft_shots.exe') 2>&1 | Where-Object { "$_" -match 'FAIL|Totals|QWARN' } |
            ForEach-Object { Write-Host "  $_" }
        if ($LASTEXITCODE -ne 0) { throw "soft-shots.ps1: ${name}: a page did not draw" }
    } finally {
        Pop-Location
    }
    return (Join-Path $work 'shots')
}

'the software renderer'
$soft = Build-Shots 'soft-shots-soft' @('-DDIL_SOFT=ON')
if ($SoftOnly) { "pictures: $soft"; exit 0 }

'OpenGL'
$gl = Build-Shots 'soft-shots-gl' @('-DDIL_SOFT=OFF')

$diff = Join-Path $root 'build\soft-shots-diff'
$args_ = @((Join-Path $PSScriptRoot 'compare.py'), $gl, $soft, '--out', $diff)
if ($Strict) { $args_ += '--strict' }
& python @args_
$code = $LASTEXITCODE
"pictures: $diff"
exit $code
