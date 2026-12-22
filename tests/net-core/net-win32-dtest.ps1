<#
.SYNOPSIS
    builds and runs net_win32_dtest.cpp -- the WinHTTP
    backend, against the real internet, now as DIL_TESTs. net_win32_test.cpp/
    net-win32-test.ps1 stay as they are.

.DESCRIPTION
    Same two-PEM extraction net-win32-test.ps1 already does (a TLS handshake
    with httpbin.org for the right root, some other root on this machine for
    the wrong one), written this time to fixed paths under
    build\net-win32-dtest\ (ca-right.pem, ca-wrong.pem) rather than passed on
    argv, since dil/test's own runner takes no argv of its own for a suite to
    read. Net::pins_and_ca skips the two custom-CA cases when they are not
    there.

    Do not pass -shuffle: Net::smoke must run first (see the comment at the
    top of net_win32_dtest.cpp).

.EXAMPLE
    .\tests\net-core\net-win32-dtest.ps1
#>
[CmdletBinding()]
param([switch] $Quiet, [switch] $NoCerts, [string] $TestArgs = '')

$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$here = $PSScriptRoot
$work = Join-Path $root 'build\net-win32-dtest'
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
Remove-Item -Force -ErrorAction SilentlyContinue $rightPem, $wrongPem

if (-not $NoCerts) {
    try {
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

        $store = New-Object Security.Cryptography.X509Certificates.X509Store 'Root', 'LocalMachine'
        $store.Open('ReadOnly')
        $other = $store.Certificates | Where-Object { $_.Thumbprint -ne $rootCert.Thumbprint } |
                 Select-Object -First 1
        $store.Close()
        if ($other) { Export-Pem $other $wrongPem }
    } catch {
        Write-Host "could not take the CA certificates off this machine: $_"
    }
}

# ---------------------------------------------------------------------------
# Build
# ---------------------------------------------------------------------------

$exe = Join-Path $work 'net-win32-dtest.exe'

$dtest = @('dil_test', 'dil_test_main') | ForEach-Object { Join-Path $root "dil\test\$_.cpp" }

$srcs = @(
    (Join-Path $here 'net_win32_dtest.cpp'),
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
    (Join-Path $root 'dil\runtime\dil_settings.cpp')) + $dtest

$cl = "cl /nologo /MP /std:c++17 /EHsc /W3 /O2 /D_CRT_SECURE_NO_WARNINGS /I$root " +
      ($srcs -join ' ') + " /Fe$exe /Fo$work\ /link /INCREMENTAL:NO winhttp.lib ole32.lib oleaut32.lib"

. (Join-Path $root 'tests\harness\dil-cl.ps1')   # Invoke-DilCl, Get-DilControls: the runtime's objects are shared
$out = Invoke-DilCl $cl -Work $work
if ($LASTEXITCODE -ne 0) {
    $out | ForEach-Object { "$_" }
    throw 'the test did not build'
}
$ours = $out | Where-Object { "$_" -match 'warning' -and "$_" -notmatch 'third_party' }
if ($ours -and -not $Quiet) { $ours | ForEach-Object { "$_" } }
if (-not $Quiet) { "built $exe" }

# ---------------------------------------------------------------------------
# Run
# ---------------------------------------------------------------------------

& $exe $TestArgs.Split(' ', [System.StringSplitOptions]::RemoveEmptyEntries) 2>&1 | ForEach-Object { "$_" }
exit $LASTEXITCODE
