<#
.SYNOPSIS
    Compiles tests\net-req\req_live.req and runs the .req layer against
    httpbin.org over the real WinHTTP backend.

.DESCRIPTION
    req-unit-test.ps1 covers the language and the runtime against a backend
    made of if-statements. This one covers what a fake backend cannot answer
    for: basic and bearer auth as a server actually reads them, a cookie jar
    across two requests, TLS with a pin that does not match, a proxy that is
    not listening, the four body forms as httpbin parses them, and a file
    result written from a real answer with progress on the way.

    It needs the internet. Exit codes: 0 all passed, 1 something failed, 2 the
    network could not be reached at all, which is not a failure of the code
    under test.

.EXAMPLE
    .\tests\net-req\req-live-test.ps1
#>
[CmdletBinding()]
param([switch] $Quiet, [switch] $NoBuildDilc)

$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$here = $PSScriptRoot
$work = Join-Path $root 'build\req-live-test'
$gen  = Join-Path $work 'gen'
New-Item -ItemType Directory -Force -Path $gen | Out-Null

$dilc = Join-Path $root 'build\dilc-host\dilc.exe'
if (-not $NoBuildDilc) {
    & (Join-Path $here 'req-build-dilc.ps1') -Quiet:$Quiet
}

& $dilc (Join-Path $here 'req_live.req') -o $gen
if ($LASTEXITCODE -ne 0) { throw 'dilc did not compile req_live.req' }
if (-not $Quiet) { "dilc wrote $gen\req_live.req.h and .cpp" }

$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs      = & $vswhere -latest -products * -property installationPath
$vcvars  = Join-Path $vs 'VC\Auxiliary\Build\vcvars64.bat'

$exe  = Join-Path $work 'req-live-test.exe'
$srcs = @(
    (Join-Path $here 'req_live_test.cpp'),
    (Join-Path $gen  'req_live.req.cpp'),
    (Join-Path $root 'dil\net\dil_net.cpp'),
    (Join-Path $root 'dil\net\dil_net_body.cpp'),
    (Join-Path $root 'dil\net\dil_net_cookies.cpp'),
    (Join-Path $root 'dil\net\dil_net_psl.cpp'),
    (Join-Path $root 'dil\runtime\dil_inflate.cpp'),
    (Join-Path $root 'dil\net\dil_net_req.cpp'),
    (Join-Path $root 'dil\net\dil_net_req_dirs.cpp'),
    (Join-Path $root 'dil\platform\dil_platform_desktop.cpp'),
    (Join-Path $root 'dil\net\dil_net_status.cpp'),
    (Join-Path $root 'dil\net\dil_net_win32.cpp'),
    (Join-Path $root 'dil\runtime\dil_log.cpp'),
    (Join-Path $root 'dil\net\dil_net_status_win32.cpp'),
    (Join-Path $root 'dil\runtime\dil_settings.cpp'))

$cl = "cl /nologo /std:c++17 /EHsc /W4 /O2 /D_CRT_SECURE_NO_WARNINGS " +
      "/I$root /I$gen " + ($srcs -join ' ') +
      " /Fe$exe /Fo$work\ /link /INCREMENTAL:NO winhttp.lib ole32.lib oleaut32.lib"

$bat = Join-Path $work 'build.bat'
Set-Content -Path $bat -Encoding ASCII -Value @('@echo off', "call `"$vcvars`" >nul 2>&1", $cl)
$out = & cmd /c $bat 2>&1
if ($LASTEXITCODE -ne 0) {
    $out | Where-Object { "$_" -match 'error' } | ForEach-Object { "$_" }
    throw 'the live test did not build'
}
$warnings = $out | Where-Object { "$_" -match 'warning' }
if ($warnings) { $warnings | ForEach-Object { "$_" } }
if (-not $Quiet) { "built $exe" }

& $exe 2>&1 | ForEach-Object { "$_" }
exit $LASTEXITCODE
