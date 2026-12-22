<#
.SYNOPSIS
    Builds and runs proxy_dtest.cpp -- NTLM against MS-NLMP's
    example, then dil::net's proxy path against proxy_server.py's proxies.

.DESCRIPTION
    Starts tests/net-http/proxy_server.py (an origin on 18180, and proxies that
    demand Basic 18181, Digest 18182, NTLM 18183, Negotiate 18184 and nothing
    18185, all on 127.0.0.1), runs the suite, and stops the server again. The
    proxies' log is build\net2-proxy\proxy.log.

    The backend under test is detail::h1::perform() over Winsock -- what
    Android uses for a request that carries proxy credentials, on java.net
    sockets there.

.EXAMPLE
    .\tests\net-http\proxy-test.ps1
#>
[CmdletBinding()]
param([switch] $Quiet, [string] $TestArgs = '')

$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$here = $PSScriptRoot
$work = Join-Path $root 'build\net2-proxy'
New-Item -ItemType Directory -Force -Path $work | Out-Null

$exe   = Join-Path $work 'proxy-test.exe'
$dtest = @('dil_test', 'dil_test_main') | ForEach-Object { Join-Path $root "dil\test\$_.cpp" }
$srcs  = @(
    (Join-Path $here 'proxy_dtest.cpp'),
    (Join-Path $root 'dil\net\dil_net.cpp'),
    (Join-Path $root 'dil\net\dil_net_body.cpp'),
    (Join-Path $root 'dil\net\dil_net_digest.cpp'),
    (Join-Path $root 'dil\net\dil_net_ntlm.cpp'),
    (Join-Path $root 'dil\net\dil_net_proxyauth.cpp'),
    (Join-Path $root 'dil\net\dil_net_h1.cpp'),
    (Join-Path $root 'dil\runtime\dil_log.cpp')) + $dtest

$cl = "cl /nologo /MP /std:c++17 /EHsc /W3 /O2 /utf-8 /D_CRT_SECURE_NO_WARNINGS /I$root " +
      ($srcs -join ' ') + " /Fe$exe /Fo$work\ /link /INCREMENTAL:NO"

. (Join-Path $root 'tests\harness\dil-cl.ps1')   # Invoke-DilCl, Get-DilControls: the runtime's objects are shared
$out = Invoke-DilCl $cl -Work $work
if ($LASTEXITCODE -ne 0) {
    $out | ForEach-Object { "$_" }
    throw 'the test did not build'
}
$ours = $out | Where-Object { "$_" -match 'warning' -and "$_" -notmatch 'dil\\test\\' }
if ($ours -and -not $Quiet) { $ours | ForEach-Object { "$_" } }
if (-not $Quiet) { "built $exe" }

$log    = Join-Path $work 'proxy.log'
$server = Start-Process -FilePath python -PassThru -WindowStyle Hidden -ArgumentList @(
    (Join-Path $here 'proxy_server.py'), '--origin', '18180',
    '--proxy', 'basic:18181', '--proxy', 'digest:18182', '--proxy', 'ntlm:18183',
    '--proxy', 'negotiate:18184', '--proxy', 'none:18185', '--log', $log, '--seconds', '300')
try {
    # Until the origin answers.
    $ready = $false
    for ($i = 0; $i -lt 50 -and -not $ready; $i++) {
        try { $c = New-Object Net.Sockets.TcpClient('127.0.0.1', 18180); $c.Close(); $ready = $true }
        catch { Start-Sleep -Milliseconds 100 }
    }
    if (-not $ready) { throw 'proxy_server.py did not start' }

    Push-Location $root
    try {
        & $exe $TestArgs.Split(' ', [System.StringSplitOptions]::RemoveEmptyEntries) 2>&1 | ForEach-Object { "$_" }
        $code = $LASTEXITCODE
    } finally { Pop-Location }
} finally {
    Stop-Process -Id $server.Id -Force -ErrorAction SilentlyContinue
}
exit $code
