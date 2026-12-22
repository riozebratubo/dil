<#
.SYNOPSIS
    compiles tests\net-req\req_test.req with dilc and
    builds and runs req_unit_dtest.cpp, which ports req_unit_test.cpp's checks
    onto dil/test. req_unit_test.cpp/req-unit-test.ps1 stay as they are.

.EXAMPLE
    .\tests\net-req\req-unit-dtest.ps1
    .\tests\net-req\req-unit-dtest.ps1 -TestArgs '-repeat 3 -shuffle'
#>
[CmdletBinding()]
param([switch] $Quiet, [switch] $NoBuildDilc, [string] $TestArgs = '',
      [string] $Dilc = '', [string] $Work = '')   # -Dilc: a dilc of your own (not built here)

$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$here = $PSScriptRoot
$work = if ($Work) { $Work } else { Join-Path $root 'build\req-unit-dtest' }
$gen  = Join-Path $work 'gen'
New-Item -ItemType Directory -Force -Path $gen | Out-Null

$dilc = if ($Dilc) { $Dilc } else { Join-Path $root 'build\dilc-host\dilc.exe' }
if (-not $NoBuildDilc -and -not $Dilc) {
    & (Join-Path $here 'req-build-dilc.ps1') -Quiet:$Quiet
}

$req = Join-Path $here 'req_test.req'
& $dilc $req -o $gen
if ($LASTEXITCODE -ne 0) { throw 'dilc did not compile req_test.req' }
if (-not $Quiet) { "dilc wrote $gen\req_test.req.h and .cpp" }

$exe = Join-Path $work 'req-unit-dtest.exe'

$dtest = @('dil_test', 'dil_test_main') | ForEach-Object { Join-Path $root "dil\test\$_.cpp" }

$srcs = @(
    (Join-Path $here 'req_unit_dtest.cpp'),
    (Join-Path $gen  'req_test.req.cpp'),
    (Join-Path $root 'dil\net\dil_net.cpp'),
    (Join-Path $root 'dil\net\dil_net_body.cpp'),
    (Join-Path $root 'dil\net\dil_net_cookies.cpp'),
    (Join-Path $root 'dil\net\dil_net_psl.cpp'),
    (Join-Path $root 'dil\runtime\dil_inflate.cpp'),
    (Join-Path $root 'dil\net\dil_net_digest.cpp'),
    (Join-Path $root 'dil\net\dil_net_watchdog.cpp'),
    (Join-Path $root 'dil\net\dil_net_req.cpp'),
    (Join-Path $root 'dil\net\dil_net_req_map.cpp'),
    (Join-Path $root 'dil\net\dil_net_req_json.cpp'),
    (Join-Path $root 'dil\net\dil_net_req_dirs.cpp'),
    (Join-Path $root 'dil\platform\dil_platform_desktop.cpp'),
    (Join-Path $root 'dil\json\dil_json.cpp'),
    (Join-Path $root 'dil\net\dil_net_status.cpp'),
    (Join-Path $root 'dil\runtime\dil_settings.cpp'),
    (Join-Path $root 'dil\runtime\dil_log.cpp')) + $dtest

# The generated header, tests\net-core for net_fake_backend.h, and this
# directory for req_test_types.h, which the .req's `native { }` includes.
$cl = "cl /nologo /MP /std:c++17 /EHsc /W3 /O2 /D_CRT_SECURE_NO_WARNINGS " +
      "/I$root /I$gen /I$root\tests\net-core /I$here " +
      ($srcs -join ' ') + " /Fe$exe /Fo$work\ /link /INCREMENTAL:NO"

. (Join-Path $root 'tests\harness\dil-cl.ps1')   # Invoke-DilCl, Get-DilControls: the runtime's objects are shared
$out = Invoke-DilCl $cl -Work $work
if ($LASTEXITCODE -ne 0) {
    $out | ForEach-Object { "$_" }
    throw 'the test did not build'
}
$ours = $out | Where-Object { "$_" -match 'warning' -and "$_" -notmatch 'third_party' }
if ($ours -and -not $Quiet) { $ours | ForEach-Object { "$_" } }
if (-not $Quiet) { "built $exe" }

& $exe $TestArgs.Split(' ', [System.StringSplitOptions]::RemoveEmptyEntries) 2>&1 | ForEach-Object { "$_" }
exit $LASTEXITCODE
