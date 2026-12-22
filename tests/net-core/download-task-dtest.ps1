<#
.SYNOPSIS
    Builds and runs download_task_dtest.cpp: dil::work's "dil.download" task
    run in-process against net_fake_backend.h (review 2026-11-01c). No DIL, no
    dilc, no window.

.EXAMPLE
    .\tests\net-core\download-task-dtest.ps1
#>
[CmdletBinding()]
param([switch] $Quiet, [string] $TestArgs = '')

$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$here = $PSScriptRoot
$work = Join-Path $root 'build\download-task-dtest'
New-Item -ItemType Directory -Force -Path $work | Out-Null

$exe = Join-Path $work 'download-task-dtest.exe'

# dil_test_main only: download_task_dtest.cpp stubs the host hooks itself.
$dtest = @('dil_test', 'dil_test_main') | ForEach-Object { Join-Path $root "dil\test\$_.cpp" }

$srcs = @(
    (Join-Path $here 'download_task_dtest.cpp'),
    (Join-Path $root 'dil\work\dil_work.cpp'),
    (Join-Path $root 'dil\work\dil_work_download.cpp'),
    (Join-Path $root 'dil\work\dil_work_none.cpp'),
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

. (Join-Path $root 'tests\harness\dil-cl.ps1')   # Invoke-DilCl: the runtime's objects are shared
$out = Invoke-DilCl $cl -Work $work
if ($LASTEXITCODE -ne 0) {
    $out | ForEach-Object { "$_" }
    throw 'the test did not build'
}
$ours = $out | Where-Object { "$_" -match 'warning' -and "$_" -notmatch 'third_party' }
if ($ours -and -not $Quiet) { $ours | ForEach-Object { "$_" } }
if (-not $Quiet) { "built $exe" }

& $exe $TestArgs.Split(' ', [System.StringSplitOptions]::RemoveEmptyEntries) 2>&1 |
    ForEach-Object { "$_" }
exit $LASTEXITCODE
