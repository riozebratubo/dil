<#
.SYNOPSIS
    Builds and runs tools\soft\soft_probe.cpp: the software renderer by itself.

.DESCRIPTION
    Three files of DIL (dil\render\dil_draw.cpp, dil_soft.cpp and dil_path.cpp, with DIL_SOFT)
    and the probe, compiled with Visual Studio's clang. The pictures land in
    build\soft-probe: sheet.png (the frame), sheet-565.png (the same to an
    RGB565 target, in bands) and sheet-budget.png (with room for few layers).
    The exit code is the probe's: 0 when every check held.

.EXAMPLE
    .\tools\soft\soft-probe.ps1
#>
$ErrorActionPreference = 'Stop'

$root    = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs      = & $vswhere -latest -products * -property installationPath
$clang   = Join-Path $vs 'VC\Tools\Llvm\x64\bin\clang++.exe'
if (-not (Test-Path $clang)) { throw "soft-probe.ps1: no clang++ at $clang (Visual Studio's 'C++ Clang tools')" }

$out = Join-Path $root 'build\soft-probe'
New-Item -ItemType Directory -Force -Path $out | Out-Null
$exe = Join-Path $out 'soft_probe.exe'

Push-Location $root
try {
    & $clang -std=c++17 -O2 -fno-exceptions -fno-rtti -Wall -Wextra -D_CRT_SECURE_NO_WARNINGS -DDIL_SOFT=1 -I . `
        tools/soft/soft_probe.cpp dil/render/dil_draw.cpp dil/render/dil_soft.cpp dil/render/dil_path.cpp -o $exe
    if ($LASTEXITCODE -ne 0) { throw 'soft-probe.ps1: the build failed' }
    & $exe $out
    $code = $LASTEXITCODE
} finally {
    Pop-Location
}
"pictures: $out"
exit $code
