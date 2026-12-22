<#
.SYNOPSIS
    Builds and runs the dil::net unit test on this machine.

.DESCRIPTION
    The test, every platform-independent dil::net translation unit and
    dil_settings.cpp (which the cookie jar persists through) -- and nothing
    else. dil::wake_host() and dil::add_frame_task_hook() are stubbed in the
    test, so none of the DIL runtime is linked and the build takes a second.

    The backend is net_fake_backend.h rather than dil_net_desktop.cpp, so the
    test has a server: one that is slow when it is asked to be, that fails
    twice and then works, that redirects, that sets a cookie and that sends
    ten megabytes -- which is what makes cancellation, retries, streaming and
    progress testable with no network in the room.

    It covers URL parsing and resolution, escaping, base64, query building,
    Headers, Request/Response shape, the whole async path (pool, worker,
    completion queue and pump()), and stage 3: the Client's defaults,
    cancellation, the retry rule, streaming to a chunk handler and to a file,
    progress, form and multipart bodies, auth headers and the cookie jar,
    persistence included. Stage 4 adds reachability: the watch going up and
    down, a change reaching a watcher on a frame and only when it changed
    something, and a simulated network winning over the real one.

.EXAMPLE
    .\tests\net-core\net-unit-test.ps1
#>
[CmdletBinding()]
param([switch] $Quiet)

$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$here = $PSScriptRoot
$work = Join-Path $root 'build\net-unit-test'
New-Item -ItemType Directory -Force -Path $work | Out-Null

$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs      = & $vswhere -latest -products * -property installationPath
$vcvars  = Join-Path $vs 'VC\Auxiliary\Build\vcvars64.bat'

$exe  = Join-Path $work 'net-unit-test.exe'
$srcs = @(
    (Join-Path $here 'net_unit_test.cpp'),
    (Join-Path $root 'dil\net\dil_net.cpp'),
    (Join-Path $root 'dil\net\dil_net_client.cpp'),
    (Join-Path $root 'dil\net\dil_net_body.cpp'),
    (Join-Path $root 'dil\net\dil_net_cookies.cpp'),
    (Join-Path $root 'dil\net\dil_net_psl.cpp'),
    (Join-Path $root 'dil\runtime\dil_inflate.cpp'),
    (Join-Path $root 'dil\net\dil_net_status.cpp'),
    (Join-Path $root 'dil\runtime\dil_settings.cpp'))

$cl = "cl /nologo /std:c++17 /EHsc /W4 /O2 /D_CRT_SECURE_NO_WARNINGS /I$root " +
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
