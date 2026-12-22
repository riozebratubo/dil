<#
.SYNOPSIS
    Builds and runs ws_dtest.cpp -- WebSocket's codec, then the
    whole portable client (threads, events, handshake, framing) against
    tests/net-http/ws_server.py, directly and through proxy_server.py's NTLM proxy.

.DESCRIPTION
    Starts ws_server.py on 18190 and proxy_server.py (origin 18180, proxies
    18181-18185) on 127.0.0.1, runs the suite, stops both. The WebSocket
    server's log is build\net2-ws\ws.log. One test waits out the five-second
    close timeout on purpose.

    -WinHttp builds the same suite against dil_net_ws_win32.cpp -- WinHTTP's
    WebSocket, what Windows runs -- instead; the tests WinHTTP answers its own
    way (no app pings, its own frame checks, no proxy for loopback) skip.

.EXAMPLE
    .\tests\net-http\ws-test.ps1
    .\tests\net-http\ws-test.ps1 -WinHttp
#>
[CmdletBinding()]
param([switch] $Quiet, [string] $TestArgs = '',
      # The opener under test: DIL's own framing over Winsock (what Android
      # runs over java.net.Socket), or WinHTTP's WebSocket (what Windows runs).
      [switch] $WinHttp)

$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$here = $PSScriptRoot
$work = Join-Path $root 'build\net2-ws'
New-Item -ItemType Directory -Force -Path $work | Out-Null

$exe   = Join-Path $work 'ws-test.exe'
$dtest = @('dil_test', 'dil_test_main') | ForEach-Object { Join-Path $root "dil\test\$_.cpp" }
$srcs  = @(
    (Join-Path $here 'ws_dtest.cpp'),
    (Join-Path $root 'dil\net\dil_net.cpp'),
    (Join-Path $root 'dil\net\dil_net_cookies.cpp'),
    (Join-Path $root 'dil\net\dil_net_psl.cpp'),
    (Join-Path $root 'dil\net\dil_net_digest.cpp'),
    (Join-Path $root 'dil\net\dil_net_ntlm.cpp'),
    (Join-Path $root 'dil\net\dil_net_proxyauth.cpp'),
    (Join-Path $root 'dil\net\dil_net_h1.cpp'),
    (Join-Path $root 'dil\net\dil_net_ws.cpp'),
    (Join-Path $root 'dil\net\dil_net_ws_frame.cpp'),
    (Join-Path $root 'dil\net\dil_net_ws_stream.cpp'),
    (Join-Path $root 'dil\runtime\dil_inflate.cpp'),
    (Join-Path $root 'dil\runtime\dil_settings.cpp'),
    (Join-Path $root 'dil\runtime\dil_log.cpp')) + $dtest

if ($WinHttp) {
    $srcs += @((Join-Path $root 'dil\net\dil_net_win32.cpp'), (Join-Path $root 'dil\net\dil_net_ws_win32.cpp'))
    $exe   = Join-Path $work 'ws-winhttp-test.exe'
}
$def = if ($WinHttp) { '/DWS_WINHTTP ' } else { '' }
$cl = "cl /nologo /MP /std:c++17 /EHsc /W3 /O2 /utf-8 /D_CRT_SECURE_NO_WARNINGS $def/I$root " +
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

$wsLog  = Join-Path $work 'ws.log'
$pxLog  = Join-Path $work 'proxy.log'
$wsSrv  = Start-Process -FilePath python -PassThru -WindowStyle Hidden -ArgumentList @(
    (Join-Path $here 'ws_server.py'), '--port', '18190', '--log', $wsLog, '--seconds', '300')
$pxSrv  = Start-Process -FilePath python -PassThru -WindowStyle Hidden -ArgumentList @(
    (Join-Path $here 'proxy_server.py'), '--origin', '18180', '--proxy', 'basic:18181',
    '--proxy', 'digest:18182', '--proxy', 'ntlm:18183', '--proxy', 'negotiate:18184',
    '--proxy', 'none:18185', '--log', $pxLog, '--seconds', '300')
try {
    foreach ($port in 18190, 18183) {
        $ready = $false
        for ($i = 0; $i -lt 50 -and -not $ready; $i++) {
            try { $c = New-Object Net.Sockets.TcpClient('127.0.0.1', $port); $c.Close(); $ready = $true }
            catch { Start-Sleep -Milliseconds 100 }
        }
        if (-not $ready) { throw "the server on $port did not start" }
    }
    Push-Location $root
    try {
        & $exe $TestArgs.Split(' ', [System.StringSplitOptions]::RemoveEmptyEntries) 2>&1 | ForEach-Object { "$_" }
        $code = $LASTEXITCODE
    } finally { Pop-Location }
} finally {
    Stop-Process -Id $wsSrv.Id -Force -ErrorAction SilentlyContinue
    Stop-Process -Id $pxSrv.Id -Force -ErrorAction SilentlyContinue
}
exit $code
