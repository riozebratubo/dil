<#
.SYNOPSIS
    Fast frames (2026-10-20): dilc cases for the Animator types and for the
    animations dilc runs in fast frames ("Fast frames" in dil/runtime/dil.h).
    Runs dilc on every tests\runtime-fast-frames\cases\*.dil.

    A case's first line says what must happen, as in the compiler-1019 corpus:

        // expect: ok             dilc succeeds without a warning; the C++ it
                                  wrote is syntax-checked with the NDK's clang
        // expect: <text>         dilc fails, and <text> is part of what it prints

    and, for an ok case, any number of lines after it:

        // has: <text>            the generated .dil.cpp holds <text>
        // lacks: <text>          ...and does not hold <text>

.EXAMPLE
    .\tests\runtime-fast-frames\cases.ps1
    .\tests\runtime-fast-frames\cases.ps1 -Filter notfast
#>
[CmdletBinding()]
param(
    [string] $Dilc = 'build\dilc\bin\dilc.exe',
    [switch] $NoSyntaxCheck,
    [string] $Out = 'build\fast-frames-cases',
    [string] $Filter = '',
    [switch] $Quiet
)

$ErrorActionPreference = 'Stop'
$root = Split-Path (Split-Path $PSScriptRoot -Parent) -Parent
$dilc = Join-Path $root $Dilc
if (-not (Test-Path $dilc)) { throw "no dilc at $dilc; build first" }

$out = Join-Path $root $Out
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

& (Join-Path $root 'tests\controls-core\gen-controls.ps1') -Dilc $dilc -Out $out

function Test-Syntax([string] $cpp) {
    $prev = $ErrorActionPreference
    $ErrorActionPreference = 'Continue'
    $diag = (& $clang --target=aarch64-linux-android24 -fsyntax-only -std=c++17 `
                -fno-exceptions -fno-rtti -Wall -Wextra `
                "-I$root" "-I$out" `
                $cpp 2>&1 | ForEach-Object { "$_" } | Out-String).Trim()
    $code = $LASTEXITCODE
    $ErrorActionPreference = $prev
    return @((($code -eq 0) -and ($diag -eq '')), $diag)
}

$failed = 0
$total = 0
foreach ($case in Get-ChildItem (Join-Path $PSScriptRoot 'cases') -Filter *.dil | Sort-Object Name) {
    if ($Filter -and -not $case.Name.Contains($Filter)) { continue }
    $lines = Get-Content $case.FullName
    if ($lines[0] -notmatch '^//\s*expect:') { continue }
    $expect = ($lines[0] -replace '^//\s*expect:\s*', '').Trim()
    $has = @(); $lacks = @()
    foreach ($l in $lines | Select-Object -Skip 1) {
        if ($l -match '^//\s*has:\s*(.+)$')   { $has   += $Matches[1].Trim(); continue }
        if ($l -match '^//\s*lacks:\s*(.+)$') { $lacks += $Matches[1].Trim(); continue }
        break
    }

    $prev = $ErrorActionPreference
    $ErrorActionPreference = 'Continue'
    $log  = (& $dilc $case.FullName -o $out 2>&1 | ForEach-Object { "$_" } | Out-String).Trim()
    $code = $LASTEXITCODE
    $ErrorActionPreference = $prev

    $ok = $false
    $detail = $log
    if ($expect -eq 'ok') {
        $ok = ($code -eq 0) -and -not ($log -match ': warning: ')
        $cpp = Join-Path $out ($case.BaseName + '.dil.cpp')
        if ($ok) {
            $text = Get-Content $cpp -Raw
            foreach ($h in $has)   { if (-not $text.Contains($h)) { $ok = $false; $detail += "`nmissing: $h" } }
            foreach ($h in $lacks) { if ($text.Contains($h))      { $ok = $false; $detail += "`nunwanted: $h" } }
        }
        if ($ok -and $clang) {
            $r = Test-Syntax $cpp
            $ok = $r[0]
            if ($r[1]) { $detail += "`n" + $r[1] }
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
        ($detail.Trim() -split "`n") | ForEach-Object { Write-Host "      $_" }
    }
    $total++
}

Write-Host ''
if ($failed) { Write-Host "$failed of $total case(s) failed" -ForegroundColor Red }
else         { Write-Host "all $total cases passed" -ForegroundColor Green }
exit $failed
