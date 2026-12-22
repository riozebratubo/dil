<#
.SYNOPSIS
    compiles tests\net-req\req_live.req and builds and
    runs req_live_dtest.cpp -- the .req layer against httpbin.org over the
    real WinHTTP backend, now as DIL_TESTs. req_live_test.cpp/
    req-live-test.ps1 stay as they are.

.DESCRIPTION
    Needs the internet. Do not pass -shuffle: ReqLive::probe must run first
    (see the comment at the top of req_live_dtest.cpp).

.EXAMPLE
    .\tests\net-req\req-live-dtest.ps1
#>
[CmdletBinding()]
param([switch] $Quiet, [switch] $NoBuildDilc, [string] $TestArgs = '',
      [string] $Dilc = '', [string] $Work = '')   # -Dilc: a dilc of your own (not built here)

$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$here = $PSScriptRoot
$work = if ($Work) { $Work } else { Join-Path $root 'build\req-live-dtest' }
$gen  = Join-Path $work 'gen'
New-Item -ItemType Directory -Force -Path $gen | Out-Null

$dilc = if ($Dilc) { $Dilc } else { Join-Path $root 'build\dilc-host\dilc.exe' }
if (-not $NoBuildDilc -and -not $Dilc) {
    & (Join-Path $here 'req-build-dilc.ps1') -Quiet:$Quiet
}

& $dilc (Join-Path $here 'req_live.req') -o $gen
if ($LASTEXITCODE -ne 0) { throw 'dilc did not compile req_live.req' }
if (-not $Quiet) { "dilc wrote $gen\req_live.req.h and .cpp" }

$exe = Join-Path $work 'req-live-dtest.exe'

$dtest = @('dil_test', 'dil_test_main') | ForEach-Object { Join-Path $root "dil\test\$_.cpp" }

$srcs = @(
    (Join-Path $here 'req_live_dtest.cpp'),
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
    (Join-Path $root 'dil\runtime\dil_settings.cpp')) + $dtest

$cl = "cl /nologo /MP /std:c++17 /EHsc /W3 /O2 /D_CRT_SECURE_NO_WARNINGS " +
      "/I$root /I$gen " + ($srcs -join ' ') +
      " /Fe$exe /Fo$work\ /link /INCREMENTAL:NO winhttp.lib ole32.lib oleaut32.lib"

. (Join-Path $root 'tests\harness\dil-cl.ps1')   # Invoke-DilCl, Get-DilControls: the runtime's objects are shared
$out = Invoke-DilCl $cl -Work $work
if ($LASTEXITCODE -ne 0) {
    $out | ForEach-Object { "$_" }
    throw 'the live test did not build'
}
$ours = $out | Where-Object { "$_" -match 'warning' -and "$_" -notmatch 'third_party' }
if ($ours -and -not $Quiet) { $ours | ForEach-Object { "$_" } }
if (-not $Quiet) { "built $exe" }

& $exe $TestArgs.Split(' ', [System.StringSplitOptions]::RemoveEmptyEntries) 2>&1 | ForEach-Object { "$_" }
exit $LASTEXITCODE
