<#
.SYNOPSIS
    Builds and runs tcp_server_test.cpp: dil::net::tcp::Server, and a Socket's queued(),
    peer() and on_drained (dil/net/dil_net_tcp.cpp). Windows only:
    the test stands in for send() through ws2_32's import.

.EXAMPLE
    .\tests\net-core\tcp-server-test.ps1
#>
[CmdletBinding()]
param([switch] $Quiet)

$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$here = $PSScriptRoot
$work = Join-Path $root 'build\tcp-server-test'
New-Item -ItemType Directory -Force -Path $work | Out-Null

$exe  = Join-Path $work 'tcp-server-test.exe'
$srcs = @((Join-Path $here 'tcp_server_test.cpp'), (Join-Path $root 'dil\net\dil_net_tcp.cpp'))
$cl   = "cl /nologo /std:c++17 /EHsc /W4 /O2 /D_CRT_SECURE_NO_WARNINGS /I$root " +
        ($srcs -join ' ') + " /Fe$exe /Fo$work\ /link /INCREMENTAL:NO ws2_32.lib"

. (Join-Path $root 'tests\harness\dil-cl.ps1')   # Invoke-DilCl, Get-DilControls: the runtime's objects are shared
$out = Invoke-DilCl $cl -Work $work
if ($LASTEXITCODE -ne 0) {
    $out | Where-Object { "$_" -match 'error|LNK' } | ForEach-Object { "$_" }
    throw 'the test did not build'
}
$ours = $out | Where-Object { "$_" -match 'warning' }
if ($ours -and -not $Quiet) { $ours | ForEach-Object { "$_" } }
if (-not $Quiet) { "built $exe" }

& $exe 2>&1 | ForEach-Object { "$_" }
exit $LASTEXITCODE
