# Builds and runs the PNG decoder's test.
#
# ported onto dil/test as png-dtest.ps1 /
# png_dtest.cpp, which runs the same cases through dil::test's own runner.
# This script and png-test.cpp are unchanged and still build and pass.
#
#   tests\runtime-png\png-test.ps1 [-Quiet]
#
# Writes the test PNGs and the compiled test into build\png-test, which is
# scratch: delete it and this script makes it again.
[CmdletBinding()]
param([switch]$Quiet)

$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$here = $PSScriptRoot
$work = Join-Path $root 'build\png-test'

New-Item -ItemType Directory -Force -Path $work | Out-Null

# ---- the cases ------------------------------------------------------------
python (Join-Path $here 'make-pngs.py') $work | ForEach-Object { if (-not $Quiet) { "$_" } }
if ($LASTEXITCODE -ne 0) { throw 'make-pngs.py failed' }

# ---- build ----------------------------------------------------------------
$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
if (-not (Test-Path $vswhere)) { throw 'vswhere.exe not found; is Visual Studio installed?' }
$vs = & $vswhere -latest -products * -property installationPath
$vcvars = Join-Path $vs 'VC\Auxiliary\Build\vcvars64.bat'
if (-not (Test-Path $vcvars)) { throw "vcvars64.bat not found under $vs" }

$exe = Join-Path $work 'png-test.exe'
$srcs = @((Join-Path $here 'png-test.cpp'), (Join-Path $root 'dil\runtime\dil_png.cpp'), (Join-Path $root 'dil\runtime\dil_inflate.cpp'))

# /W4 /WX: the decoder is parsed by three compilers, so it may not lean on any
# one of them being lenient. No quotes around the paths: they have no spaces,
# and a quoted path ending in a backslash is read as an escaped quote.
$cl = "cl /nologo /std:c++17 /EHsc /W4 /WX /O2 /D_CRT_SECURE_NO_WARNINGS /I$root " +
      (($srcs -join ' ')) + " /Fe$exe /Fo$work\ /link /INCREMENTAL:NO"

# Through a .bat rather than a nested `cmd /c "..."`: cmd's rule for which
# quotes it strips from such a string is not worth reasoning about.
$bat = Join-Path $work 'build.bat'
Set-Content -Path $bat -Encoding ASCII -Value @('@echo off', "call `"$vcvars`" >nul 2>&1", $cl)
$out = & cmd /c $bat 2>&1
if ($LASTEXITCODE -ne 0) {
    $out | ForEach-Object { "$_" }
    throw 'the test did not build'
}
if (-not $Quiet) { $out | ForEach-Object { "$_" } }

# ---- run ------------------------------------------------------------------
& $exe $work 2>&1 | ForEach-Object { "$_" }
exit $LASTEXITCODE
