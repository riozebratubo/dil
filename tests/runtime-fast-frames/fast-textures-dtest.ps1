<#
.SYNOPSIS
    Fast frames and the textures their kept list samples: a popup's frame that
    rewrites one (a wiped font atlas page, a gradient's ramp row given to
    another) makes the next fast frame refuse; the font atlas adding a glyph
    leaves its page's version alone, and a wipe moves it. fast-test.dil is the
    screen; built and run by tests\regress\dtest-run.ps1, which gives it a GL
    context.

.EXAMPLE
    .\tests\runtime-fast-frames\fast-textures-dtest.ps1
#>
[CmdletBinding()]
param([switch] $Quiet)   # tests\dil-test.ps1 passes it; dtest-run.ps1 has no quiet mode

$ErrorActionPreference = 'Stop'
$run = Join-Path (Split-Path -Parent $PSScriptRoot) 'regress\dtest-run.ps1'
& $run -Dir '..\runtime-fast-frames' -Dil 'fast-test.dil' -Cpp 'fast_textures_dtest.cpp'
exit $LASTEXITCODE
