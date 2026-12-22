<#
.SYNOPSIS
    Configures, builds and runs one dil_add_test() CMake suite: tests\dil-test.ps1's
    worker, run once per suite in a process of its own so suites can run side by side.

.DESCRIPTION
    Everything goes to stdout (dil-test.ps1 sends it to the suite's log). The last
    line is always `dil-test-result: <result>;<passed>;<failed>`, which is what
    dil-test.ps1 reads back; the exit code is 0 when nothing failed.

    The suite is configured with DIL_PREBUILT_DILC=ON: dil-test.ps1 builds dilc
    once before any suite starts, so no suite rebuilds build\dilc while another
    one is using it.

    -ConfigureOnly stops after the configure, so the keys of the shared builds
    the project wants are written (its build dir's dil_shared_support.txt); -Key
    builds one of those, and nothing else. tests\dil-test.ps1 does both for all
    its CMake suites, side by side, before any suite starts: no suite then
    waits, a job slot held, while another builds what they share.

.EXAMPLE
    .\tests\harness\cmake-suite.ps1 -Dir dil\test\selftest -Work build\dt-dil-test-selftest
    .\tests\harness\cmake-suite.ps1 -Dir dil\test\selftest -Work build\dt-dil-test-selftest -ConfigureOnly
    .\tests\harness\cmake-suite.ps1 -Key ab4f3fc020d1
#>
param(
    [string] $Dir,
    [string] $Work,
    # A ctest -R regex, as dil-test.ps1's own -Test. (-Filter is the old name.)
    [Alias('Filter')] [string] $Test,
    [switch] $Rebuild,
    [switch] $ConfigureOnly,
    # One shared build (build\dt-support\<Key>), alone.
    [string] $Key
)

$ErrorActionPreference = 'Stop'

function Result([string] $result, [int] $passed, [int] $failed) {
    Write-Output "dil-test-result: $result;$passed;$failed"
    exit ([int]($failed -gt 0))
}

$vswhere  = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs       = & $vswhere -latest -products * -property installationPath
$cmakeBin = Join-Path $vs 'Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin'
$cmake    = Join-Path $cmakeBin 'cmake.exe'
$ctest    = Join-Path $cmakeBin 'ctest.exe'

if (-not $Key -and (-not $Dir -or -not $Work)) { throw 'cmake-suite.ps1: -Dir and -Work, or -Key' }
if ($Rebuild -and $Work -and (Test-Path $Work)) { Remove-Item -Recurse -Force $Work }

# cmake and ctest report on stderr too (warnings, "Errors while running CTest"):
# that is output to log and count, not a reason to stop.
$ErrorActionPreference = 'Continue'

$root   = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$shared = Join-Path $root 'build\dt-support'

# ccache, asked for with DIL_CCACHE=1 (and on the PATH): a file the suites compile
# alike is compiled once for all of them. MSBuild runs a copy of ccache named
# cl.exe (build\dt-ccache) once a file (UseMultiToolTask: ccache caches one file
# a call, not cl's /MP), and CCACHE_BASEDIR makes the paths relative, so two
# build\dt-* dirs, at the same depth, hit each other's entries. Not by default:
# measured 2026-10-30, a clean run took 1,511 s with it and 1,272 s without, and
# a warm one the same. The generated controls -- most of what the suites share
# -- name their own build dir in their #line directives, so no two suites'
# copies are the same file (3.8% hits), and one cl a file costs more than /MP.
# Without it the globals are cleared, so a build dir that had it stops using it.
$ccache = if (-not $env:DIL_CCACHE) { $null } else { (Get-Command ccache -ErrorAction SilentlyContinue).Source }
$vsGlobals = '-DCMAKE_VS_GLOBALS='
if ($ccache) {
    $shimDir = Join-Path $root 'build\dt-ccache'
    $shim    = Join-Path $shimDir 'cl.exe'
    if (-not (Test-Path $shim) -or (Get-Item $shim).LastWriteTimeUtc -ne (Get-Item $ccache).LastWriteTimeUtc) {
        New-Item -ItemType Directory -Force -Path $shimDir | Out-Null
        Copy-Item -Force $ccache "$shim.$PID"
        Move-Item -Force "$shim.$PID" $shim
    }
    $vcVer = (Get-Content (Join-Path $vs 'VC\Auxiliary\Build\Microsoft.VCToolsVersion.default.txt') -TotalCount 1).Trim()
    $env:CCACHE_COMPILER = Join-Path $vs "VC\Tools\MSVC\$vcVer\bin\Hostx64\x64\cl.exe"
    $env:CCACHE_BASEDIR  = $root
    # Not TrackFileAccess=false, which ccache's notes have: without MSBuild's file
    # tracking nothing is up to date, every build compiles (from the cache) and
    # archives dil_support.lib again -- while another suite links it (LNK1104).
    $vsGlobals = "-DCMAKE_VS_GLOBALS=CLToolExe=cl.exe;CLToolPath=$shimDir;UseMultiToolTask=true"
    "ccache: $ccache"
}

# `cmake --build` of $dir, which a run killed half way cannot leave looking
# current: a marker is written before and taken away after (the build done,
# whether or not it succeeded), so a marker found means the last build of this
# tree was cut off -- objects truncated but newer than their sources, which
# MSBuild would then link ("LNK1136: invalid or corrupt file", 2026-10-31) --
# and this one starts clean.
function Invoke-GuardedBuild([string] $dir) {
    $mark  = Join-Path $dir '.dil-build-running'
    $clean = @(if (Test-Path $mark) { '--clean-first' })
    Set-Content -Path $mark -Encoding ASCII -Value "$PID"
    $out = @(& $cmake --build $dir --config Release --parallel @clean -- /nologo /verbosity:minimal 2>&1)
    $code = $LASTEXITCODE
    Remove-Item -Force -ErrorAction SilentlyContinue $mark
    $global:LASTEXITCODE = $code
    return $out
}

# One shared build, under its own mutex: returns @{ Code; Out }.
function Build-SharedKey([string] $key) {
    $kdir  = Join-Path $shared $key
    $mutex = New-Object System.Threading.Mutex($false, "Local\dil-ss-$key")
    try {
        try { [void]$mutex.WaitOne() } catch [System.Threading.AbandonedMutexException] { }
        $ss = @(& $cmake -S (Join-Path $root 'dil\cmake\shared_support') -B (Join-Path $kdir 'build') -A x64 `
                    "-DDIL_SS_RECIPE=$((Join-Path $kdir 'recipe.cmake') -replace '\\', '/')" $vsGlobals 2>&1)
        if ($LASTEXITCODE -eq 0) {
            $ss += @(Invoke-GuardedBuild (Join-Path $kdir 'build'))
        }
        return @{ Code = $LASTEXITCODE; Out = $ss }
    } finally {
        $mutex.ReleaseMutex()
        $mutex.Dispose()
    }
}

function Write-SharedKeyResult([string] $key, $r) {
    "shared $(if ($key -like 'ctl-*') { 'controls' } else { 'dil_support' }) $key ($(Join-Path $shared $key))"
    if ($r.Code -ne 0) {
        $r.Out | ForEach-Object { "$_" }
        ''
        '--- errors ---'
        $r.Out | Where-Object { "$_" -match 'error C|error LNK|fatal error|error MSB|CMake Error' } |
            Select-Object -First 40 | ForEach-Object { "$_" }
        Result "shared $(if ($key -like 'ctl-*') { 'controls' } else { 'dil_support' }) build failed" 0 1
    }
}

if ($Key) {
    Write-SharedKeyResult $Key (Build-SharedKey $Key)
    Result 'built' 0 0
}

$configure = & $cmake -S $Dir -B $Work -A x64 -DDIL_PREBUILT_DILC=ON "-DDIL_SHARED_SUPPORT_DIR=$($shared -replace '\\', '/')" $vsGlobals 2>&1
if ($LASTEXITCODE -ne 0) {
    $configure | ForEach-Object { "$_" }
    Result 'configure failed' 0 1
}

# The dil_support this project links, and its controls' code, each built once
# for every project with the same flags (dil/cmake/dil_shared_support.cmake):
# here, before the project, by tests\harness\shared-support, in the order the
# project wrote their keys (dil_support's, then the controls' 'ctl-' one). The
# first suite of a key builds it; one that comes while it does waits, then
# finds it up to date. A project that kept its own wrote no key.
$keyFile = Join-Path $Work 'dil_shared_support.txt'
$keys = if (Test-Path $keyFile) { @(Get-Content $keyFile | ForEach-Object { $_.Trim() } | Where-Object { $_ }) } else { @() }
if ($ConfigureOnly) {
    $keys | ForEach-Object { "dil-shared-key: $_" }
    Result 'configured' 0 0
}
foreach ($k in $keys) {
    Write-SharedKeyResult $k (Build-SharedKey $k)
}

$build = Invoke-GuardedBuild $Work
if ($LASTEXITCODE -ne 0) {
    # The error lines first, so the tail dil-test.ps1 shows is the part that matters.
    $build | ForEach-Object { "$_" }
    ''
    '--- errors ---'
    $build | Where-Object { "$_" -match 'error C|error LNK|fatal error|error MSB' } |
        Select-Object -First 40 | ForEach-Object { "$_" }
    Result 'build failed' 0 1
}

# Tests within a suite run side by side too: none binds a port, and the ones
# with scratch files name them per test (an app's sandbox per process).
$ctestArgs = @('--test-dir', $Work, '-C', 'Release', '-L', 'dil', '-j', "$env:NUMBER_OF_PROCESSORS", '--output-on-failure')
if ($Test) { $ctestArgs += @('-R', $Test) }
$out = & $ctest @ctestArgs 2>&1
$out | ForEach-Object { "$_" }

# A suite that ran nothing has not passed: a -Test that matched no test, or a
# suite whose tests are not labelled `dil`, is a mistake to be told about.
$m = $out | Select-String '(\d+)% tests passed, (\d+) tests failed out of (\d+)' | Select-Object -Last 1
if (-not $m) { Result 'no tests ran' 0 1 }
$failed = [int]$m.Matches[0].Groups[2].Value
$total  = [int]$m.Matches[0].Groups[3].Value
if ($total -eq 0) { Result 'no tests ran' 0 1 }
Result 'ran' ($total - $failed) $failed
