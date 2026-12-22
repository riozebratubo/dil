<#
.SYNOPSIS
    Checks DIL's HEIC path on Windows (WIC) against libheif's decode.

.DESCRIPTION
    make-heics.py needs pillow-heif, which this keeps in its own venv,
    build\imgvenv (made, and pillow-heif installed into it, the first time).
    Scratch output in build\heic-test.
#>
[CmdletBinding()]
param([switch] $Quiet)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$venv = Join-Path $root 'build\imgvenv'
$py   = Join-Path $venv 'Scripts\python.exe'
if (-not (Test-Path $py)) {
    & py -m venv $venv
    & $py -m pip install --quiet pillow pillow-heif numpy
}
& (Join-Path $PSScriptRoot 'host-test.ps1') -Generator make-heics.py -Test heic-test.cpp `
    -Sources 'dil\runtime\dil_heic_win32.cpp', 'dil\runtime\dil_heif.cpp' -Libs windowscodecs.lib, ole32.lib `
    -Work heic-test -Python $py -Quiet:$Quiet
exit $LASTEXITCODE
