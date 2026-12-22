<#
.SYNOPSIS
    Builds and runs DIL Test's own suite (dil/test/selftest).

.DESCRIPTION
    Configures dil/test/selftest with Visual Studio's CMake into
    build\dil-test-selftest, builds it (Release) and runs ctest on it. The
    failing halves' output is compared with dil/test/selftest/expected/.

    -Update rewrites expected/ from this build's output instead of comparing;
    review the result with `git diff dil/test/selftest/expected`.

.EXAMPLE
    .\tests\harness\selftest.ps1
    .\tests\harness\selftest.ps1 -Update
    .\tests\harness\selftest.ps1 -Rebuild
#>
[CmdletBinding()]
param(
    [switch] $Update,
    [switch] $Rebuild
)

$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$src  = Join-Path $root 'dil\test\selftest'
$work = Join-Path $root 'build\dil-test-selftest'
if ($Rebuild -and (Test-Path $work)) { Remove-Item -Recurse -Force $work }

$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs      = & $vswhere -latest -products * -property installationPath
$bin     = Join-Path $vs 'Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin'
$cmake   = Join-Path $bin 'cmake.exe'
$ctest   = Join-Path $bin 'ctest.exe'

$upd = if ($Update) { 'ON' } else { 'OFF' }
& $cmake -S $src -B $work -A x64 "-DUPDATE_EXPECTED=$upd" | Out-Null
if ($LASTEXITCODE -ne 0) { throw 'the self-test did not configure' }

$out = & $cmake --build $work --config Release --parallel -- /nologo /verbosity:minimal 2>&1
if ($LASTEXITCODE -ne 0) {
    $out | Where-Object { "$_" -match 'error C|error LNK|fatal error|error MSB|warning C' } |
        Select-Object -First 80 | ForEach-Object { "$_" }
    throw 'the self-test did not build'
}
$out | Where-Object { "$_" -match 'warning C' } | Select-Object -First 40 | ForEach-Object { "$_" }

& $ctest --test-dir $work -C Release --output-on-failure
$code = $LASTEXITCODE
if ($Update) {
    & $cmake -S $src -B $work -DUPDATE_EXPECTED=OFF | Out-Null
    'expected/ rewritten; review: git diff dil/test/selftest/expected'
}
exit $code
