# Builds and runs png_dtest.cpp, the port of png-test.ps1
# onto dil/test: same cases (make-pngs.py's PNGs, decoded and compared
# byte-for-byte), now DIL_TEST/DIL_TEST_ROWS cases with dil/test's own runner
# instead of one hand-rolled tally. png-test.ps1 stays as it was.
#
#   tests\runtime-png\png-dtest.ps1 [-Quiet]
#
# Writes the test PNGs and the compiled test into build\png-dtest, which is
# scratch: delete it and this script makes it again.
[CmdletBinding()]
param([switch]$Quiet)

$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$here = $PSScriptRoot
$work = Join-Path $root 'build\png-dtest'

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

$exe = Join-Path $work 'png_dtest.exe'
$srcs = @(
    (Join-Path $here 'png_dtest.cpp'),
    (Join-Path $root 'dil\runtime\dil_png.cpp'),
    (Join-Path $root 'dil\runtime\dil_inflate.cpp'),
    (Join-Path $root 'dil\runtime\dil_log.cpp'),
    (Join-Path $root 'dil\runtime\dil_after.cpp'),
    (Join-Path $root 'dil\test\dil_test.cpp'),
    (Join-Path $root 'dil\test\dil_test_loop.cpp'),
    (Join-Path $root 'dil\test\dil_test_main.cpp'),
    (Join-Path $root 'dil\test\dil_test_host.cpp'))

# /W3, not png-test.ps1's /W4 /WX: dil/test's own sources (dil_test.cpp and
# friends) are only ever built at /W3 (dil_test.cmake's own choice), and this
# script compiles them in the same command line as png_dtest.cpp.
$cl = "cl /nologo /MP /std:c++17 /EHsc /W3 /O2 /D_CRT_SECURE_NO_WARNINGS /I$root " +
      (($srcs -join ' ')) + " /Fe$exe /Fo$work\ /link /INCREMENTAL:NO"

. (Join-Path $root 'tests\harness\dil-cl.ps1')   # Invoke-DilCl, Get-DilControls: the runtime's objects are shared
$out = Invoke-DilCl $cl -Work $work
if ($LASTEXITCODE -ne 0) {
    $out | ForEach-Object { "$_" }
    throw 'the test did not build'
}
if (-not $Quiet) { $out | ForEach-Object { "$_" } }

# ---- run --------------------------------------------------------------
# Run from $work, where make-pngs.py wrote the fixtures: png_dtest.cpp reads
# them by a plain relative name, and dil_test_main's own argv is for the
# runner's flags (-filter, -repeat, ...), not a directory.
Push-Location $work
& $exe 2>&1 | ForEach-Object { "$_" }
$code = $LASTEXITCODE
Pop-Location
exit $code
