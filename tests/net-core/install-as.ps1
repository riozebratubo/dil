<#
.SYNOPSIS
    Build and install a DIL app project under a different package name.

.DESCRIPTION
    MIUI refuses `adb install` of a package the phone has never seen
    (INSTALL_FAILED_USER_RESTRICTED) until someone approves it on the device,
    which makes a brand-new sample impossible to test over adb alone. This
    builds the project with its manifest's package temporarily swapped for one
    that IS installed, installs over that, and puts the manifest back.

    It is a verification aid, not part of the build: the APK it leaves in out\
    carries the borrowed package name. Rebuild the project normally afterwards.

.EXAMPLE
    .\tests\net-core\install-as.ps1 -Sample fetch -Package com.example.dilmin -Serial <serial>
#>
[CmdletBinding()]
param(
    [Parameter(Mandatory = $true)] [string] $Sample,
    [Parameter(Mandatory = $true)] [string] $Package,
    [string] $Serial = $env:ANDROID_SERIAL
)

$ErrorActionPreference = 'Stop'
$root     = Split-Path (Split-Path $PSScriptRoot -Parent) -Parent
$manifest = Join-Path $root "samples\$Sample\AndroidManifest.xml"
if (-not (Test-Path $manifest)) { throw "no manifest at $manifest" }

$original = Get-Content $manifest -Raw
$backup   = "$manifest.orig"
Set-Content -LiteralPath $backup -Value $original -NoNewline

try {
    # Every mention of the package, not only the attribute: a FileProvider's
    # authority is "<package>.dilfileprovider", and native code builds its
    # content:// URIs from the package it is installed as.
    $own = [regex]::Match($original, 'package="([^"]+)"').Groups[1].Value
    $swapped = if ($own) { $original.Replace($own, $Package) }
               else { [regex]::Replace($original, 'package="[^"]+"', "package=`"$Package`"", 1) }
    Set-Content -LiteralPath $manifest -Value $swapped -NoNewline

    # A hashtable, not an array: splatting an array passes the elements
    # positionally, and build.ps1's first positional parameter is -Abi.
    $buildArgs = @{ Project = (Join-Path $root "samples\$Sample"); Install = $true }
    if ($Serial) { $buildArgs['Serial'] = $Serial }
    & (Join-Path $root 'build.ps1') @buildArgs
    if ($LASTEXITCODE) { throw 'build/install failed' }
}
finally {
    Set-Content -LiteralPath $manifest -Value $original -NoNewline
    Remove-Item -LiteralPath $backup -ErrorAction SilentlyContinue
    Write-Host "manifest restored: $manifest"
}
