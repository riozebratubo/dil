<#
.SYNOPSIS
    Checks the frame-at-a-time GIF reader on disposal 2 and 3 animations
    against Pillow and against decode_gif. Scratch output in build\gif-stream-test.
#>
[CmdletBinding()]
param([switch] $Quiet)
& (Join-Path $PSScriptRoot 'host-test.ps1') -Generator make-gifs-disposal.py -Test gif-stream-test.cpp `
    -Sources 'dil\runtime\dil_gif.cpp' -Work gif-stream-test -Quiet:$Quiet
exit $LASTEXITCODE
