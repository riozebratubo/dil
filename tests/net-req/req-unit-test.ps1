<#
.SYNOPSIS
    Compiles tests\net-req\req_test.req with dilc and runs the .req unit test.

.DESCRIPTION
    Two steps, which is the point: dilc turns the .req into C++, and the C++ is
    compiled and run against a backend that is not a network. So the test
    covers the compiler's output and the runtime that reads it in one go -- if
    the emitter and dil/net/dil_net_req.h ever disagree, this is where it
    shows.

    The backend is tests\net-core\net_fake_backend.h, the same server made of
    if-statements the dil::net test uses. dil::wake_host(),
    dil::add_frame_task_hook() and dil::run_frame_tasks() are stubbed in the
    test, so none of the DIL runtime is linked and the build takes a second.

    Pass -Dump to see the resolved .req -- every block as it stands once `use`
    has been applied -- instead of running anything.

.EXAMPLE
    .\tests\net-req\req-unit-test.ps1

.EXAMPLE
    .\tests\net-req\req-unit-test.ps1 -Dump
#>
[CmdletBinding()]
param([switch] $Quiet, [switch] $Dump, [switch] $NoBuildDilc)

$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$here = $PSScriptRoot
$work = Join-Path $root 'build\req-unit-test'
$gen  = Join-Path $work 'gen'
New-Item -ItemType Directory -Force -Path $gen | Out-Null

# dilc, built straight with cl rather than through the app's nested CMake
# project: this is a compiler edit loop, not a build.
$dilc = Join-Path $root 'build\dilc-host\dilc.exe'
if (-not $NoBuildDilc) {
    & (Join-Path $here 'req-build-dilc.ps1') -Quiet:$Quiet
}

$req = Join-Path $here 'req_test.req'

if ($Dump) {
    & $dilc --dump-req $req
    exit $LASTEXITCODE
}

& $dilc $req -o $gen
if ($LASTEXITCODE -ne 0) { throw 'dilc did not compile req_test.req' }
if (-not $Quiet) { "dilc wrote $gen\req_test.req.h and .cpp" }

$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs      = & $vswhere -latest -products * -property installationPath
$vcvars  = Join-Path $vs 'VC\Auxiliary\Build\vcvars64.bat'

$exe  = Join-Path $work 'req-unit-test.exe'
$srcs = @(
    (Join-Path $here 'req_unit_test.cpp'),
    (Join-Path $gen  'req_test.req.cpp'),
    (Join-Path $root 'dil\net\dil_net.cpp'),
    (Join-Path $root 'dil\net\dil_net_body.cpp'),
    (Join-Path $root 'dil\net\dil_net_cookies.cpp'),
    (Join-Path $root 'dil\net\dil_net_psl.cpp'),
    (Join-Path $root 'dil\runtime\dil_inflate.cpp'),
    (Join-Path $root 'dil\net\dil_net_digest.cpp'),     # D4: `auth digest`, when a block names it
    (Join-Path $root 'dil\net\dil_net_watchdog.cpp'),   # D4: `timeout first-byte`/`stall`
    (Join-Path $root 'dil\net\dil_net_req.cpp'),
    (Join-Path $root 'dil\net\dil_net_req_map.cpp'),
    (Join-Path $root 'dil\net\dil_net_req_json.cpp'),
    (Join-Path $root 'dil\net\dil_net_req_dirs.cpp'),
    (Join-Path $root 'dil\platform\dil_platform_desktop.cpp'),
    (Join-Path $root 'dil\json\dil_json.cpp'),
    (Join-Path $root 'dil\net\dil_net_status.cpp'),
    (Join-Path $root 'dil\runtime\dil_settings.cpp'))

# The generated header, tests\net-core for net_fake_backend.h, and this
# directory for req_test_types.h, which the .req's `native { }` includes.
$cl = "cl /nologo /std:c++17 /EHsc /W4 /O2 /D_CRT_SECURE_NO_WARNINGS " +
      "/I$root /I$gen /I$root\tests\net-core /I$here " +
      ($srcs -join ' ') + " /Fe$exe /Fo$work\ /link /INCREMENTAL:NO"

$bat = Join-Path $work 'build.bat'
Set-Content -Path $bat -Encoding ASCII -Value @('@echo off', "call `"$vcvars`" >nul 2>&1", $cl)
$out = & cmd /c $bat 2>&1
if ($LASTEXITCODE -ne 0) {
    $out | Where-Object { "$_" -match 'error' } | ForEach-Object { "$_" }
    throw 'the test did not build'
}
$warnings = $out | Where-Object { "$_" -match 'warning' }
if ($warnings) { $warnings | ForEach-Object { "$_" } }
if (-not $Quiet) { "built $exe" }

& $exe 2>&1 | ForEach-Object { "$_" }
exit $LASTEXITCODE
