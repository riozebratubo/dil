<#
.SYNOPSIS
    Checks v2.5's animation and state rules against the dilc the last build made.

.DESCRIPTION
    Runs dilc on every tests\runtime-anim\cases\*.dil. A case's first line says what
    must happen:

        // expect: ok          dilc succeeds, and the C++ it wrote is then
                               syntax-checked with the NDK's clang for arm64
                               (-fsyntax-only: nothing is produced); a warning
                               counts as a failure
        // expect: <text>      dilc fails, and <text> is part of what it prints

    Builds nothing: dilc must already exist, from build.ps1 or preview.ps1.
    Error output is turned into plain text, so PowerShell does not wrap each
    line of it in a NativeCommandError.
    Generated files go to build\dil-v4-cases\.

.EXAMPLE
    .\tests\lang-logic-types\stage1-cases.ps1
    .\tests\lang-logic-types\stage1-cases.ps1 -Quiet
    .\tests\lang-logic-types\stage1-cases.ps1 -NoSyntaxCheck
#>
[CmdletBinding()]
param(
    [string] $Dilc = 'build\dilc\bin\dilc.exe',
    [switch] $NoSyntaxCheck,

    # Print only what failed, and the count. Everything passing is one line.
    [switch] $Quiet
)

$ErrorActionPreference = 'Stop'
$root = Split-Path (Split-Path $PSScriptRoot -Parent) -Parent
$dilc = Join-Path $root $Dilc
if (-not (Test-Path $dilc)) { throw "no dilc at $dilc; build first" }

$out = Join-Path $root 'build\dil-v2.5-cases'
New-Item -ItemType Directory -Force $out | Out-Null

$clang = $null
if (-not $NoSyntaxCheck) {
    $sdk = if ($env:ANDROID_SDK_ROOT) { $env:ANDROID_SDK_ROOT }
           elseif ($env:ANDROID_HOME) { $env:ANDROID_HOME }
           else { Join-Path $env:LOCALAPPDATA 'Android\Sdk' }
    $ndk = Get-ChildItem (Join-Path $sdk 'ndk') -Directory |
           Sort-Object { [version]$_.Name } | Select-Object -Last 1
    $clang = Join-Path $ndk.FullName 'toolchains\llvm\prebuilt\windows-x86_64\bin\clang++.exe'
}

# The controls DIL ships with, generated into the same directory: a case that
# writes `Button { }` gets button.dil.h included for it, and the syntax check
# has to be able to find it.
& (Join-Path $root 'tests\controls-core\gen-controls.ps1') -Dilc $dilc -Out $out

$failed = 0
$total = 0
foreach ($case in Get-ChildItem (Join-Path $PSScriptRoot 'cases') -Filter *.dil | Sort-Object Name) {
    $expect = ((Get-Content $case.FullName -TotalCount 1) -replace '^//\s*expect:\s*', '').Trim()

    $prev = $ErrorActionPreference
    $ErrorActionPreference = 'Continue'
    $log  = (& $dilc $case.FullName -o $out 2>&1 | ForEach-Object { "$_" } | Out-String).Trim()
    $code = $LASTEXITCODE
    $ErrorActionPreference = $prev

    $ok     = $false
    $detail = $log
    if ($expect -eq 'ok') {
        $ok = $code -eq 0
        if ($ok -and $clang) {
            $cpp = Join-Path $out ($case.BaseName + '.dil.cpp')
            $ErrorActionPreference = 'Continue'
            $diag = (& $clang --target=aarch64-linux-android24 -fsyntax-only -std=c++17 `
                        -fno-exceptions -fno-rtti -Wall -Wextra `
                        "-I$root" "-I$(Join-Path $root 'third_party\imgui')" "-I$out" `
                        $cpp 2>&1 | ForEach-Object { "$_" } | Out-String).Trim()
            $clangCode = $LASTEXITCODE
            $ErrorActionPreference = $prev
            $ok = ($clangCode -eq 0) -and ($diag -eq '')
            $detail = if ($diag) { $diag } else { 'dilc ok; generated C++ is clean under clang -Wall -Wextra' }
        }
    } else {
        $ok = ($code -ne 0) -and $log.Contains($expect)
    }

    if ($ok) {
        if (-not $Quiet) { Write-Host ("PASS  {0}" -f $case.Name) -ForegroundColor Green }
    } else {
        $failed++
        Write-Host ("FAIL  {0}   (expected: {1})" -f $case.Name, $expect) -ForegroundColor Red
    }
    if ($detail -and (-not $Quiet -or -not $ok)) {
        ($detail -split "`n") | ForEach-Object { Write-Host "      $_" }
    }
    $total++
}

Write-Host ''
if ($failed) { Write-Host "$failed of $total case(s) failed" -ForegroundColor Red }
else         { Write-Host "all $total cases passed" -ForegroundColor Green }
exit $failed
