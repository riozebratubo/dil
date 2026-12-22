<#
.SYNOPSIS
    Runs every built Windows app (out\*-win64\*.exe) with --shot and collects one
    screenshot each in <Out> (default build\win-shots), as PNG. The Windows side of
    "built, run and checked".

.EXAMPLE
    tools\windows\win-shots.ps1
    tools\windows\win-shots.ps1 -Only blank,demo -Renderer gl -Out build\win-shots-gl
#>
param(
    [string] $Out = 'build\win-shots',
    [string[]] $Only = @(),
    [string] $Renderer = '',      # '', 'gl' or 'd3d11'
    [switch] $Warp,
    [int] $Frames = 8,
    [int] $TimeoutSeconds = 30,
    [string] $Extra = ''
)

$ErrorActionPreference = 'Continue'
$root = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$Out  = if ([IO.Path]::IsPathRooted($Out)) { $Out } else { Join-Path $root $Out }
New-Item -ItemType Directory -Force -Path $Out | Out-Null
$Only = @($Only | ForEach-Object { $_ -split ',' } | Where-Object { $_ })

foreach ($dir in (Get-ChildItem (Join-Path $root 'out') -Directory -Filter '*-win64')) {
    $label = $dir.Name -replace '-win64$', ''
    if ($Only.Count -and $Only -notcontains $label) { continue }
    $exe = Get-ChildItem $dir.FullName -Filter '*.exe' | Select-Object -First 1
    if (-not $exe) { continue }
    $bmp = Join-Path $Out "$label.bmp"
    Remove-Item $bmp -ErrorAction SilentlyContinue
    $args = @('--shot', $bmp, '--shot-frames', $Frames, '--log')
    if ($Renderer) { $args += @('--renderer', $Renderer) }
    if ($Warp) { $args += '--warp' }
    if ($Extra) { $args += $Extra.Split(' ') }
    $p = Start-Process -FilePath $exe.FullName -ArgumentList $args -PassThru
    $done = $p.WaitForExit($TimeoutSeconds * 1000)
    if (-not $done) { $p.Kill(); $p.WaitForExit() }
    if (Test-Path $bmp) {
        python -c "from PIL import Image; import sys; Image.open(sys.argv[1]).save(sys.argv[2])" $bmp ([IO.Path]::ChangeExtension($bmp, 'png'))
        '{0,-22} shot' -f $label
    } else {
        '{0,-22} NO SHOT ({1})' -f $label, $(if ($done) { "exit $($p.ExitCode)" } else { 'timed out' })
    }
}
