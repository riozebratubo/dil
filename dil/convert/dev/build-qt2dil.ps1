<#
.SYNOPSIS
    Builds qt2dil (dil/convert) -- the Qt -> DIL converter -- and dilc beside it.

.DESCRIPTION
    qt2dil is a host tool over dilc_core (dil/compiler). It builds in
    build\qt2dil\ and comes out as build\qt2dil\bin\qt2dil.exe. The configure
    uses the same generator as the dilc the app builds use, so the two never
    disagree about the compiler.

.EXAMPLE
    .\dil\convert\dev\build-qt2dil.ps1
    .\dil\convert\dev\build-qt2dil.ps1 -Clean
#>
[CmdletBinding()]
param(
    [switch] $Clean,
    [string] $Config = 'Release'
)

$ErrorActionPreference = 'Stop'
$root  = Split-Path (Split-Path (Split-Path $PSScriptRoot -Parent) -Parent) -Parent
$build = Join-Path $root 'build\qt2dil'

# The cmake the dilc build already uses (Visual Studio's), else whatever is on PATH.
$cmake = $null
$cache = Join-Path $root 'build\dilc\build\CMakeCache.txt'
if (Test-Path $cache) {
    $line = Select-String -Path $cache -Pattern '^CMAKE_COMMAND:INTERNAL=(.*)$' | Select-Object -First 1
    if ($line) { $cmake = $line.Matches[0].Groups[1].Value }
}
if (-not $cmake -or -not (Test-Path $cmake)) { $cmake = (Get-Command cmake -ErrorAction Stop).Source }

# ...and its generator (the Visual Studio this machine has), else cmake's default.
$generator = @()
if (Test-Path $cache) {
    $line = Select-String -Path $cache -Pattern '^CMAKE_GENERATOR:INTERNAL=(.*)$' | Select-Object -First 1
    if ($line) { $generator = @('-G', $line.Matches[0].Groups[1].Value) }
}

if ($Clean -and (Test-Path $build)) { Remove-Item -Recurse -Force $build }

# Always configure: qt2dil's sources are a glob, and the Visual Studio generator does not re-glob by itself.
& $cmake -S (Join-Path $root 'dil\compiler') -B $build @generator -A x64 `
    -DDILC_BUILD_CONVERTER=ON "-DQT2DIL_OUTPUT_DIR=$build\bin" | Out-Null
if ($LASTEXITCODE) { throw 'cmake configure failed' }

& $cmake --build $build --config $Config --target qt2dil -- /m /v:minimal /nologo
if ($LASTEXITCODE) { throw 'qt2dil build failed' }
Write-Host "qt2dil      $build\bin\qt2dil.exe"
