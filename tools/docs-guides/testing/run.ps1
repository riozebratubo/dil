<#
.SYNOPSIS
    Builds samples\testingguide\tests (docs/TESTING.md's suite) in
    build\dt-testingguide and runs one or all of its executables directly,
    from the tests' own directory (so golden/ paths resolve as under ctest).

.EXAMPLE
    .\tools\docs-guides\testing\run.ps1
    .\tools\docs-guides\testing\run.ps1 -Exe screen_test -TestArgs 'SplitterScreen/picture*','-update-goldens'
    .\tools\docs-guides\testing\run.ps1 -NoBuild -Exe split_test -TestArgs '-functions'
#>
param(
    [string]   $Exe = '',
    [string[]] $TestArgs = @(),
    [switch]   $NoBuild
)

$ErrorActionPreference = 'Stop'
$root  = Resolve-Path (Join-Path $PSScriptRoot '..\..\..')
$tests = Join-Path $root 'samples\testingguide\tests'
$work  = Join-Path $root 'build\dt-testingguide'

$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs      = & $vswhere -latest -products * -property installationPath
$cmake   = Join-Path $vs 'Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe'

if (-not $NoBuild) {
    if (-not (Test-Path (Join-Path $work 'CMakeCache.txt'))) {
        & $cmake -S $tests -B $work -A x64 -DDIL_PREBUILT_DILC=ON | Out-Null
        if ($LASTEXITCODE) { throw 'configure failed' }
    }
    $out = & $cmake --build $work --config Release --parallel -- /nologo /verbosity:minimal 2>&1
    if ($LASTEXITCODE) {
        $out | Where-Object { "$_" -match 'error ' } | Select-Object -First 30 | ForEach-Object { "$_" }
        throw 'build failed'
    }
}

$exes = if ($Exe) { @($Exe) } else { @('split_test', 'rates_test', 'history_test', 'screen_test', 'splitter_dil_test') }
$failed = 0
Push-Location $tests
try {
    foreach ($e in $exes) {
        & (Join-Path $work "Release\$e.exe") @TestArgs
        if ($LASTEXITCODE) { $failed += $LASTEXITCODE }
    }
} finally { Pop-Location }
exit $failed
