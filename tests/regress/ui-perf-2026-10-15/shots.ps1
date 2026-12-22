<#
.SYNOPSIS
    UI perf fix round (2026-10-15): shoots a fixed set of previews with D3D11 and GL
    into build\uiperf\<Tag>\, and with -Against compares them with another tag's.

.EXAMPLE
    .\tests\regress\ui-perf-2026-10-15\shots.ps1 -Tag base -Build
    .\tests\regress\ui-perf-2026-10-15\shots.ps1 -Tag s1 -Build -Against base
    .\tests\regress\ui-perf-2026-10-15\shots.ps1 -Tag s1 -Only gfx,demo -Against base
#>
[CmdletBinding()]
param(
    [Parameter(Mandatory)] [string] $Tag,
    [switch] $Build,
    [string] $Against = '',
    [string[]] $Only = @(),
    [string[]] $Extra = @()
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent (Split-Path -Parent (Split-Path -Parent $PSScriptRoot))
Set-Location $root

# app dir suffix -> list of (name, extra preview args)
$sets = [ordered]@{
    'gfx'                       = @(0, 700, 1400, 2100, 2800, 3500, 4200, 4900, 5600, 6300) | ForEach-Object { , @("s$_", @('--set', "scroll=$_")) }
    'demo'                      = @( , @('gallery', @('ControlsGallery'))) + @( , @('main', @()))
    'calculatortheme-material2'  = @( , @('main', @()))
    'calculatortheme-materialyou' = @( , @('main', @()))
    'calculatortheme-fluent'      = @( , @('main', @()))
    'calculatortheme-cupertino'   = @( , @('main', @()))
    'calculatortheme-simple'      = @( , @('main', @()))
    'm2gallery'                = @( , @('main', @()))
    'complextext'               = @( , @('main', @()))
    'canvas-probe'              = @( , @('main', @()))
    'docpage'                   = @( , @('main', @()))
    'dashboard'                 = @( , @('main', @()))
}

$out = Join-Path $root "build\uiperf\$Tag"
New-Item -ItemType Directory -Force $out | Out-Null

$cmakeDir = Get-ChildItem "$env:LOCALAPPDATA\Android\Sdk\cmake" -Directory |
    Sort-Object { [version]($_.Name -replace '[^0-9.].*$', '') } | Select-Object -Last 1 -ExpandProperty FullName

foreach ($app in $sets.Keys) {
    if ($Only.Count -and -not ($Only -contains $app)) { continue }
    $dir = "build\arm64-v8a-$app"
    if ($Build) {
        $o = & "$cmakeDir\bin\cmake.exe" --build $dir --target preview 2>&1 | Out-String
        if ($LASTEXITCODE) {
            ($o -split "`n" | Where-Object { $_ -match 'error [A-Z]+[0-9A-F]+:|FAILED:|error:' } | Select-Object -First 30) -join "`n"
            throw "preview build failed: $app"
        }
        Write-Host "built $app"
    }
    $exe = Join-Path $root "$dir\dil-preview\bin\dil-preview.exe"
    foreach ($s in $sets[$app]) {
        $name = $s[0]; $args2 = $s[1]
        $common = @('--no-font-pull', '--no-watch', '--zoom', '0.5', '--frames', '30', '--frame-time', '16ms') + $Extra
        $first = @(); $rest = @()
        foreach ($a in $args2) { if ($a -notmatch '^--' -and $first.Count -eq 0 -and $rest.Count -eq 0) { $first += $a } else { $rest += $a } }
        & $exe @first @common @rest --shot "$out\$app-$name.bmp" | Out-Null
        & $exe @first @common @rest --renderer gl --shot "$out\$app-$name-gl.bmp" | Out-Null
    }
}

if ($Against) {
    python "$PSScriptRoot\compare.py" "$root\build\uiperf\$Against" $out
}
