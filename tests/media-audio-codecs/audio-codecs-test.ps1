<#
.SYNOPSIS
    audio-codecs.ps1 -CppOnly: the Opus and MP3 encoders, the Opus decoder
    (whole, in pieces and after a seek) and the converter, without the Python
    second opinion -- under a name tests\dil-test.ps1 can list.

.EXAMPLE
    .\tests\media-audio-codecs\audio-codecs-test.ps1
#>
[CmdletBinding()]
param([switch] $Quiet)

$ErrorActionPreference = 'Stop'
& (Join-Path $PSScriptRoot 'audio-codecs.ps1') -CppOnly
exit $LASTEXITCODE
