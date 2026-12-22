# Builds and runs gif_dtest.cpp, the port of gif-test.ps1
# onto dil/test: same four GIFs (make-gifs.py) and the same truncation and
# corruption sweeps, now DIL_TEST/DIL_TEST_ROWS cases with dil/test's own
# runner instead of one hand-rolled tally. gif-test.ps1 stays as it was.
#
#   tests\runtime-visuals\gif-dtest.ps1 [-Quiet]
#
# Writes the test GIFs and the compiled test into build\gif-dtest, which is
# scratch: delete it and this script makes it again.
[CmdletBinding()]
param([switch]$Quiet)

$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$here = $PSScriptRoot
$work = Join-Path $root 'build\gif-dtest'
New-Item -ItemType Directory -Force -Path $work | Out-Null

$made = & py (Join-Path $here 'make-gifs.py') $work
if ($LASTEXITCODE -ne 0) { $made | ForEach-Object { "$_" }; throw 'could not make the GIFs' }
if (-not $Quiet) { $made | ForEach-Object { "$_" } }

$exe = Join-Path $work 'gif_dtest.exe'

$dtest = @('dil_test', 'dil_test_loop', 'dil_test_main', 'dil_test_host') |
    ForEach-Object { Join-Path $root "dil\test\$_.cpp" }

$srcs = @((Join-Path $here 'gif_dtest.cpp'), (Join-Path $root 'dil\runtime\dil_gif.cpp'),
          (Join-Path $root 'dil\runtime\dil_log.cpp'), (Join-Path $root 'dil\runtime\dil_after.cpp')) + $dtest

$cl = "cl /nologo /MP /std:c++17 /EHsc /W3 /O2 /D_CRT_SECURE_NO_WARNINGS /I$root " +
      ($srcs -join ' ') + " /Fe$exe /Fo$work\ /link /INCREMENTAL:NO"

. (Join-Path $root 'tests\harness\dil-cl.ps1')   # Invoke-DilCl, Get-DilControls: the runtime's objects are shared
$out = Invoke-DilCl $cl -Work $work
if ($LASTEXITCODE -ne 0) {
    $out | ForEach-Object { "$_" }
    throw 'the test did not build'
}
$ours = $out | Where-Object { "$_" -match 'warning' -and "$_" -notmatch 'third_party' }
if ($ours) { $ours | ForEach-Object { "$_" } }
if (-not $Quiet) { "built $exe" }

# Run from $work, where make-gifs.py wrote the fixtures.
Push-Location $work
& $exe 2>&1 | ForEach-Object { "$_" }
$code = $LASTEXITCODE
Pop-Location
exit $code
