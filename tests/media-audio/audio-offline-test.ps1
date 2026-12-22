<#
.SYNOPSIS
    audio_dtest.cpp offline: the decoders, the resampler, the mixer, Player and
    Clip, with the device tests skipped -- audio-test.ps1 -Offline, under a name
    tests\dil-test.ps1 can list (it passes no arguments). Windows only: the
    build links WASAPI, so it is not a *-dtest.ps1 the Linux runner would port.

.EXAMPLE
    .\tests\media-audio\audio-offline-test.ps1
#>
[CmdletBinding()]
param([switch] $Quiet)

$ErrorActionPreference = 'Stop'
& (Join-Path $PSScriptRoot 'audio-test.ps1') -Offline -Quiet:$Quiet
exit $LASTEXITCODE
