<#
.SYNOPSIS
    Builds and runs the check on DIL's WebP decoder.

.DESCRIPTION
    make-webps.py writes lossy, lossless, alpha and animated WebPs with Pillow
    (and some by hand: raw and filtered alpha planes, blended partial frames)
    and, beside each, the RGBA of every frame as libwebp composes it. DIL's
    decoder does what libwebp does, so it has to match exactly.

    Scratch output goes to build\webp-test.

.EXAMPLE
    .\tests\media-image-formats\webp-test.ps1
#>
[CmdletBinding()]
param([switch] $Quiet)
& (Join-Path $PSScriptRoot 'host-test.ps1') -Generator make-webps.py -Test webp-test.cpp `
    -Sources 'dil\runtime\dil_webp.cpp' -Work webp-test -Quiet:$Quiet
exit $LASTEXITCODE
