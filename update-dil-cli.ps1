<#
.SYNOPSIS
    Builds the dil command-line tool (dil/cli) for this desktop and puts it here, at the root of the checkout.

.DESCRIPTION
    dil.exe on Windows; dil-linux-<arch> and dil-macos on Linux and macOS, where this hands over to
    update-dil-cli.sh (a plain dil there would be the dil/ folder's name). The copy there is replaced.
    It is not in git: each machine builds its own.

    The tool works with the DIL checkout it is in, so put this folder on PATH rather than copying it
    somewhere else. What it does is in dil/cli/README.md.

.EXAMPLE
    .\update-dil-cli.ps1
    .\update-dil-cli.ps1 -Clean
#>
[CmdletBinding()]
param(
    # Delete the build folder first.
    [switch] $Clean
)
$ErrorActionPreference = 'Stop'

if ($IsLinux -or $IsMacOS) {
    $pass = @(if ($Clean) { '--clean' })
    & bash (Join-Path $PSScriptRoot 'update-dil-cli.sh') @pass
    exit $LASTEXITCODE
}

$build = Join-Path $PSScriptRoot 'build\dil-cli'
$dest  = Join-Path $PSScriptRoot 'dil.exe'
if ($Clean -and (Test-Path -LiteralPath $build)) { Remove-Item -LiteralPath $build -Recurse -Force }

# Visual Studio's CMake: new enough to know its own generator.
$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
$vs = if (Test-Path $vswhere) { & $vswhere -latest -products * -property installationPath }
$cmake = if ($vs) { Join-Path $vs 'Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe' }
if (-not $cmake -or -not (Test-Path $cmake)) { throw 'Visual Studio with its C++ tools and CMake was not found (install-deps-windows.ps1)' }

& $cmake -S (Join-Path $PSScriptRoot 'dil\cli') -B $build -A x64 | Out-Host
if ($LASTEXITCODE) { throw "the tool did not configure (exit $LASTEXITCODE)" }
& $cmake --build $build --config Release -- /nologo /verbosity:minimal | Out-Host
if ($LASTEXITCODE) { throw "the tool did not build (exit $LASTEXITCODE)" }

try { Copy-Item -LiteralPath (Join-Path $build 'Release\dil.exe') -Destination $dest -Force }
catch { throw "could not replace $dest; is a dil still running (an install takes minutes)? $($_.Exception.Message)" }

Write-Host ''
Write-Host "-> $dest"
$onPath = ($env:PATH -split ';' | ForEach-Object { $_.TrimEnd('\') }) -contains $PSScriptRoot
if (-not $onPath) { Write-Host "   (add $PSScriptRoot to PATH to run it as dil)" }
