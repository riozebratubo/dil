<#
.SYNOPSIS
    Builds and runs the dil::net WinHTTP test: the desktop backend, against the
    real internet.

.DESCRIPTION
    net-unit-test.ps1 covers the platform-independent core with a fake server.
    This one covers the half that leaves out -- dil/net/dil_net_win32.cpp and
    dil/net/dil_net_status_win32.cpp -- and for that there has to be a real
    server, so it talks to httpbin.org and speed.cloudflare.com: a GET, a POST,
    redirects, gzip, HEAD, headers, basic auth, a timeout, a bad host, a
    refused cleartext URL, retries, a 2 MB download with progress, a cancelled
    50 MB one, a streamed body, an upload from a file, a chunked upload,
    multipart, cookies, certificate pinning and a custom CA -- and then
    dil::net::status() over the Network List Manager.

    The two CA cases need certificates. The script takes them off this machine
    rather than carrying any: it opens a TLS connection to httpbin.org, keeps
    the root its chain ends at as ca-right.pem, and picks some other root out
    of the local store as ca-wrong.pem. Without them those two cases say they
    were skipped.

    Exit codes: 0 all passed, 1 something failed, 2 the network could not be
    reached at all (which is not a failure of the code under test).

.EXAMPLE
    .\tests\net-core\net-win32-test.ps1
#>
[CmdletBinding()]
param([switch] $Quiet, [switch] $NoCerts)

$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$here = $PSScriptRoot
$work = Join-Path $root 'build\net-win32-test'
New-Item -ItemType Directory -Force -Path $work | Out-Null

# ---------------------------------------------------------------------------
# The two PEMs, off this machine
# ---------------------------------------------------------------------------

function Export-Pem($cert, $path) {
    $b64 = [Convert]::ToBase64String($cert.RawData)
    $out = "-----BEGIN CERTIFICATE-----`n"
    for ($i = 0; $i -lt $b64.Length; $i += 64) {
        $out += $b64.Substring($i, [Math]::Min(64, $b64.Length - $i)) + "`n"
    }
    $out += "-----END CERTIFICATE-----`n"
    Set-Content -Path $path -Encoding ASCII -Value $out
}

$rightPem = Join-Path $work 'ca-right.pem'
$wrongPem = Join-Path $work 'ca-wrong.pem'
$certsReady = $false

if (-not $NoCerts) {
    try {
        # The root httpbin.org's certificate actually chains to: shake hands
        # with it, keep the certificate it presented, and build the chain from
        # that the way Windows would.
        $tcp = New-Object Net.Sockets.TcpClient 'httpbin.org', 443
        $ssl = New-Object Net.Security.SslStream (
                   $tcp.GetStream(), $false,
                   [Net.Security.RemoteCertificateValidationCallback] {
                       param($s, $c, $ch, $e) return $true })
        $ssl.AuthenticateAsClient('httpbin.org')
        $leaf = New-Object Security.Cryptography.X509Certificates.X509Certificate2 (
                    $ssl.RemoteCertificate)
        $ssl.Dispose()
        $tcp.Dispose()

        $chain = New-Object Security.Cryptography.X509Certificates.X509Chain
        $null  = $chain.Build($leaf)
        $rootCert = $chain.ChainElements[$chain.ChainElements.Count - 1].Certificate
        Export-Pem $rootCert $rightPem

        # Any other root on this machine: one that certainly did not sign it.
        $store = New-Object Security.Cryptography.X509Certificates.X509Store 'Root', 'LocalMachine'
        $store.Open('ReadOnly')
        $other = $store.Certificates | Where-Object { $_.Thumbprint -ne $rootCert.Thumbprint } |
                 Select-Object -First 1
        $store.Close()
        if ($other) {
            Export-Pem $other $wrongPem
            $certsReady = $true
        }
    } catch {
        Write-Host "could not take the CA certificates off this machine: $_"
    }
}

# ---------------------------------------------------------------------------
# Build
# ---------------------------------------------------------------------------

$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs      = & $vswhere -latest -products * -property installationPath
$vcvars  = Join-Path $vs 'VC\Auxiliary\Build\vcvars64.bat'

$exe  = Join-Path $work 'net-win32-test.exe'
$srcs = @(
    (Join-Path $here 'net_win32_test.cpp'),
    (Join-Path $root 'dil\net\dil_net.cpp'),
    (Join-Path $root 'dil\net\dil_net_client.cpp'),
    (Join-Path $root 'dil\net\dil_net_body.cpp'),
    (Join-Path $root 'dil\net\dil_net_cookies.cpp'),
    (Join-Path $root 'dil\net\dil_net_psl.cpp'),
    (Join-Path $root 'dil\runtime\dil_inflate.cpp'),
    (Join-Path $root 'dil\net\dil_net_status.cpp'),
    (Join-Path $root 'dil\net\dil_net_win32.cpp'),
    (Join-Path $root 'dil\runtime\dil_log.cpp'),
    (Join-Path $root 'dil\net\dil_net_status_win32.cpp'),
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

# ---------------------------------------------------------------------------
# Run
# ---------------------------------------------------------------------------

if ($certsReady) {
    & $exe $rightPem $wrongPem 2>&1 | ForEach-Object { "$_" }
} else {
    & $exe 2>&1 | ForEach-Object { "$_" }
}
exit $LASTEXITCODE
