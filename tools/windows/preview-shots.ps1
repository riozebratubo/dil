<#
.SYNOPSIS
    the plan's gate: a screenshot of every sample and converted app from
    its preview, so a before and an after can be compared pixel for pixel.

.DESCRIPTION
    For each app: builds its preview (unless -NoBuild), copies the preview's
    bin\ folder to <Out>\bin\<app>\ (so the exact executable that took the shots
    can be run again), and writes <Out>\<app>.bmp with a locked frame clock so
    animations are caught on the same frame every time.

    Compare two runs with tools\windows\compare-shots.py.

.EXAMPLE
    tools\windows\preview-shots.ps1 -Out build\w1-before
    tools\windows\preview-shots.ps1 -Out build\w1-after
    python tools\windows\compare-shots.py build\w1-before build\w1-after
#>
param(
    [Parameter(Mandatory)] [string] $Out,
    [string[]] $Only = @(),
    [switch] $NoBuild,
    # Rerun the copies of the executables saved in $Out\bin instead of the ones
    # in the build directories (for telling nondeterminism from a regression).
    [switch] $FromSaved,
    [string] $Extra = ''
)

$ErrorActionPreference = 'Continue'
$root = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$Out  = if ([IO.Path]::IsPathRooted($Out)) { $Out } else { Join-Path $root $Out }
New-Item -ItemType Directory -Force -Path $Out, (Join-Path $Out 'bin') | Out-Null
$Only = @($Only | ForEach-Object { $_ -split ',' } | Where-Object { $_ })

# build dir suffix, preview args
$apps = @(
    'blank', 'btprobe', 'demo', 'docpage', 'fetch', 'icons', 'notes', 'pickprobe', 'qry',
    'reorderprobe', 'sql', 'winprobe'
)

$sdk = Join-Path $env:LOCALAPPDATA 'Android\Sdk'
$cmakeDir = Get-ChildItem (Join-Path $sdk 'cmake') -Directory |
    Sort-Object { [version]($_.Name -replace '[^0-9.].*$', '') } | Select-Object -Last 1 -ExpandProperty FullName
$cmake = Join-Path $cmakeDir 'bin\cmake.exe'

foreach ($app in $apps) {
    if ($Only.Count -and $Only -notcontains $app) { continue }
    $build = Join-Path $root "build\arm64-v8a-$app"
    $bin   = Join-Path $build 'dil-preview\bin'
    $saved = Join-Path $Out "bin\$app"

    if (-not $FromSaved) {
        if (-not $NoBuild) {
            $log = & $cmake --build $build --target preview 2>&1 | ForEach-Object { "$_" }
            if (-not (Test-Path (Join-Path $bin 'dil-preview.exe'))) {
                "{0,-20} BUILD FAILED" -f $app
                $log | Select-Object -Last 20 | ForEach-Object { "    $_" }
                continue
            }
        }
        New-Item -ItemType Directory -Force -Path $saved | Out-Null
        Get-ChildItem $bin -File | Where-Object { $_.Name -ne 'ui_reload.dll' -and $_.Extension -ne '.pdb' } |
            ForEach-Object { Copy-Item $_.FullName $saved -Force }
    }
    $exe = Join-Path $saved 'dil-preview.exe'
    if (-not (Test-Path $exe)) { "{0,-20} no saved executable" -f $app; continue }

    $shot = Join-Path $Out "$app.bmp"
    Remove-Item $shot -ErrorAction SilentlyContinue
    $args = @('--no-panel', '--zoom', '0.35', '--frame-time', '16ms', '--frames', '12',
              '--no-watch', '--no-font-pull', '--shot', $shot)
    if ($Extra) { $args += $Extra.Split(' ') }
    $work = Join-Path $Out "run\$app"
    New-Item -ItemType Directory -Force -Path $work | Out-Null
    $p = Start-Process -FilePath $exe -ArgumentList $args -WorkingDirectory $work -PassThru -Wait `
        -RedirectStandardOutput (Join-Path $work 'out.txt') -RedirectStandardError (Join-Path $work 'err.txt')
    $ok = Test-Path $shot
    "{0,-20} {1}  exit {2}" -f $app, $(if ($ok) { 'shot' } else { 'NO SHOT' }), $p.ExitCode
}
