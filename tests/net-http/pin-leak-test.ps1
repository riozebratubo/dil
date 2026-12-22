<#
.SYNOPSIS
    Proves that on Windows a wrong certificate pin is refused
    before any byte of the request -- headers included -- reaches the server.

.DESCRIPTION
    Makes a self-signed certificate for 127.0.0.1 with openssl (under
    build\net2-pin), starts tests\net-http\tls_log_server.py on 18443 (it writes
    down every byte each connection is sent after the handshake), and runs
    pin_leak_dtest.cpp over the real WinHTTP backend: a POST with an
    Authorization header and a wrong pin must leave "bytes 0" in the log.

.EXAMPLE
    .\tests\net-http\pin-leak-test.ps1
#>
[CmdletBinding()]
param([switch] $Quiet)

$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$here = $PSScriptRoot
$work = Join-Path $root 'build\net2-pin'
New-Item -ItemType Directory -Force -Path $work | Out-Null

$cert = Join-Path $work 'cert.pem'
$key  = Join-Path $work 'key.pem'
if (-not (Test-Path $cert)) {
    $openssl = (Get-Command openssl -ErrorAction SilentlyContinue).Source
    if (-not $openssl) { $openssl = 'C:\Program Files\Git\mingw64\bin\openssl.exe' }
    # openssl reports its progress on stderr, which is not a failure.
    $ErrorActionPreference = 'Continue'
    & $openssl req -x509 -newkey rsa:2048 -nodes -keyout $key -out $cert -days 30 -subj '/CN=127.0.0.1' `
        -addext 'subjectAltName=IP:127.0.0.1' 2>&1 | Out-Null
    $ErrorActionPreference = 'Stop'
    if (-not (Test-Path $cert)) { throw 'openssl did not make a certificate' }
}

$exe   = Join-Path $work 'pin-leak-test.exe'
$dtest = @('dil_test', 'dil_test_main') | ForEach-Object { Join-Path $root "dil\test\$_.cpp" }
$srcs  = @(
    (Join-Path $here 'pin_leak_dtest.cpp'),
    (Join-Path $root 'dil\net\dil_net.cpp'),
    (Join-Path $root 'dil\net\dil_net_body.cpp'),
    (Join-Path $root 'dil\net\dil_net_win32.cpp'),
    (Join-Path $root 'dil\runtime\dil_log.cpp')) + $dtest

$cl = "cl /nologo /MP /std:c++17 /EHsc /W3 /O2 /utf-8 /D_CRT_SECURE_NO_WARNINGS /I$root " +
      ($srcs -join ' ') + " /Fe$exe /Fo$work\ /link /INCREMENTAL:NO"
. (Join-Path $root 'tests\harness\dil-cl.ps1')   # Invoke-DilCl, Get-DilControls: the runtime's objects are shared
$out = Invoke-DilCl $cl -Work $work
if ($LASTEXITCODE -ne 0) {
    $out | ForEach-Object { "$_" }
    throw 'the test did not build'
}
if (-not $Quiet) { "built $exe" }

$srv = Start-Process -FilePath python -PassThru -WindowStyle Hidden -ArgumentList @(
    (Join-Path $here 'tls_log_server.py'), '--port', '18443', '--cert', $cert, '--key', $key,
    '--log', (Join-Path $work 'tls.log'), '--seconds', '120')
try {
    $ready = $false
    for ($i = 0; $i -lt 50 -and -not $ready; $i++) {
        try { $c = New-Object Net.Sockets.TcpClient('127.0.0.1', 18443); $c.Close(); $ready = $true }
        catch { Start-Sleep -Milliseconds 100 }
    }
    if (-not $ready) { throw 'tls_log_server.py did not start' }
    Start-Sleep -Milliseconds 300   # the readiness probe's own connection, logged and gone
    Push-Location $root
    try {
        & $exe 2>&1 | ForEach-Object { "$_" }
        $code = $LASTEXITCODE
    } finally { Pop-Location }
} finally {
    Stop-Process -Id $srv.Id -Force -ErrorAction SilentlyContinue
}
exit $code
