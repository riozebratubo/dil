<#
.SYNOPSIS
    What a ShaderEffect computes, on OpenGL and on Direct3D 11 (review
    2026-11-12e): a do-while left by `break` or `return` in its first pass,
    and integer constants that wrap, which fxc compiled to other numbers than
    GLSL gives. One program with both backends (tests\regress\dtest-run.ps1
    -D3D11), run once with each; Direct3D on its software rasteriser, which
    every machine has. Windows only.

.EXAMPLE
    .\tests\lang-gfx\shader-values-dtest.ps1
#>
[CmdletBinding()]
param([switch] $Quiet)   # tests\dil-test.ps1 passes it; dtest-run.ps1 has no quiet mode

$ErrorActionPreference = 'Stop'
$run = Join-Path (Split-Path -Parent $PSScriptRoot) 'regress\dtest-run.ps1'
$bad = 0
try {
    foreach ($mode in @('gl', 'd3d11')) {
        Remove-Item Env:DIL_TEST_RENDERER, Env:DIL_TEST_WARP -ErrorAction SilentlyContinue
        if ($mode -eq 'd3d11') {
            $env:DIL_TEST_RENDERER = 'd3d11'
            $env:DIL_TEST_WARP     = '1'
        }
        "--- $mode"
        & $run -Dir '..\lang-gfx' -Dil 'shader-values-probe.dil' -Cpp 'shader_values_probe_dtest.cpp' -D3D11
        if ($LASTEXITCODE -ne 0) { $bad = 1 }
    }
}
finally {
    Remove-Item Env:DIL_TEST_RENDERER, Env:DIL_TEST_WARP -ErrorAction SilentlyContinue
}
exit $bad
