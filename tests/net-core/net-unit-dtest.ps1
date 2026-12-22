<#
.SYNOPSIS
    builds and runs net_unit_dtest.cpp, which ports
    net_unit_test.cpp's checks onto dil/test. No DIL, no dilc, no window.
    net_unit_test.cpp/net-unit-test.ps1 stay as they are.

.DESCRIPTION
    Registration order matters (see the comment at the top of
    net_unit_dtest.cpp): do not pass -shuffle to this suite. -repeat alone is
    fine.

.EXAMPLE
    .\tests\net-core\net-unit-dtest.ps1
    .\tests\net-core\net-unit-dtest.ps1 -TestArgs '-repeat 3'
#>
[CmdletBinding()]
param([switch] $Quiet, [string] $TestArgs = '')

$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$here = $PSScriptRoot
$work = Join-Path $root 'build\net-unit-dtest'
New-Item -ItemType Directory -Force -Path $work | Out-Null

$exe = Join-Path $work 'net-unit-dtest.exe'

# dil_test_main only: net_unit_dtest.cpp keeps its own wake_host()/
# add_frame_task_hook() stubs (it reads dil::g_wakes/dil::g_hooks, which
# dil_test_host.cpp's own stand-ins do not keep), so dil_test_host.cpp is not
# linked here.
$dtest = @('dil_test', 'dil_test_main') | ForEach-Object { Join-Path $root "dil\test\$_.cpp" }

$srcs = @(
    (Join-Path $here 'net_unit_dtest.cpp'),
    (Join-Path $root 'dil\net\dil_net.cpp'),
    (Join-Path $root 'dil\net\dil_net_client.cpp'),
    (Join-Path $root 'dil\net\dil_net_body.cpp'),
    (Join-Path $root 'dil\net\dil_net_cookies.cpp'),
    (Join-Path $root 'dil\net\dil_net_psl.cpp'),
    (Join-Path $root 'dil\runtime\dil_inflate.cpp'),
    (Join-Path $root 'dil\net\dil_net_status.cpp'),
    (Join-Path $root 'dil\runtime\dil_settings.cpp'),
    (Join-Path $root 'dil\runtime\dil_log.cpp')) + $dtest

$cl = "cl /nologo /MP /std:c++17 /EHsc /W3 /O2 /D_CRT_SECURE_NO_WARNINGS /I$root " +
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

# The suite writes its scratch files under build\net-unit-dtest\ (a relative
# path, read against whatever directory this script is invoked from -- the
# repo root, as every other tools\ script assumes).
& $exe $TestArgs.Split(' ', [System.StringSplitOptions]::RemoveEmptyEntries) 2>&1 |
    ForEach-Object { "$_" }
exit $LASTEXITCODE
