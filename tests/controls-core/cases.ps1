<#
.SYNOPSIS
    Checks v10's controls and theming rules against the dilc the last build made.

.DESCRIPTION
    Runs dilc on every tests\controls-core\cases\*.dil. A case's first line says what
    must happen:

        // expect: ok             dilc succeeds without a warning, and the C++ it
                                  wrote is then syntax-checked with the NDK's
                                  clang for arm64 (-fsyntax-only: nothing is
                                  produced), with and without DIL_PREVIEW; a
                                  clang warning counts as a failure
        // expect: warning: <t>   dilc succeeds, prints a warning containing <t>,
                                  and the C++ is syntax-checked as for ok
        // expect: <text>         dilc fails, and <text> is part of what it prints

    and its second line, optionally, which styles it is compiled under:

        // style: material        (the default) or simple, or both

    Every control of each style is generated first, into
    build\dil-v10-cases\<style>\, which is where the cases go too.

.EXAMPLE
    .\tests\controls-core\cases.ps1
    .\tests\controls-core\cases.ps1 -Quiet
    .\tests\controls-core\cases.ps1 -Filter theme
#>
[CmdletBinding()]
param(
    [string] $Dilc = 'build\dilc\bin\dilc.exe',
    [switch] $NoSyntaxCheck,
    [string] $Filter = '',
    [switch] $Quiet
)

$ErrorActionPreference = 'Stop'
$root = Split-Path (Split-Path $PSScriptRoot -Parent) -Parent
$dilc = Join-Path $root $Dilc
if (-not (Test-Path $dilc)) { throw "no dilc at $dilc; build first" }
$controls = Join-Path $root 'dil\controls'

$clang = $null
if (-not $NoSyntaxCheck) {
    $sdk = if ($env:ANDROID_SDK_ROOT) { $env:ANDROID_SDK_ROOT }
           elseif ($env:ANDROID_HOME) { $env:ANDROID_HOME }
           else { Join-Path $env:LOCALAPPDATA 'Android\Sdk' }
    $ndk = Get-ChildItem (Join-Path $sdk 'ndk') -Directory |
           Sort-Object { [version]$_.Name } | Select-Object -Last 1
    $clang = Join-Path $ndk.FullName 'toolchains\llvm\prebuilt\windows-x86_64\bin\clang++.exe'
}

$outs = @{}
foreach ($style in 'material', 'simple') {
    $o = Join-Path $root "build\dil-v10-cases\$style"
    & (Join-Path $PSScriptRoot 'gen-controls.ps1') -Dilc $dilc -Out $o -Style $style
    $outs[$style] = $o
}

function Test-Syntax([string] $cpp, [string] $out) {
    $prev = $ErrorActionPreference
    $ErrorActionPreference = 'Continue'
    $diag = ''
    $code = 0
    foreach ($def in @(), @('-DDIL_PREVIEW')) {
        $diag = (& $clang --target=aarch64-linux-android24 -fsyntax-only -std=c++17 `
                    -fno-exceptions -fno-rtti -Wall -Wextra @def `
                    "-I$root" "-I$out" `
                    $cpp 2>&1 | ForEach-Object { "$_" } | Out-String).Trim()
        $code = $LASTEXITCODE
        if ($code -ne 0 -or $diag -ne '') { break }
    }
    $ErrorActionPreference = $prev
    return @(($code -eq 0) -and ($diag -eq ''), $diag)
}

$failed = 0
$total = 0
foreach ($case in Get-ChildItem (Join-Path $PSScriptRoot 'cases') -Filter *.dil | Sort-Object Name) {
    if ($Filter -and -not $case.Name.Contains($Filter)) { continue }
    $head   = Get-Content $case.FullName -TotalCount 2
    $expect = ($head[0] -replace '^//\s*expect:\s*', '').Trim()
    $styles = @('material')
    if ($head.Count -gt 1 -and $head[1] -match '^//\s*style:\s*(\w+)') {
        $styles = if ($Matches[1] -eq 'both') { @('material', 'simple') } else { @($Matches[1]) }
    }

    foreach ($style in $styles) {
        $out = $outs[$style]
        $prev = $ErrorActionPreference
        $ErrorActionPreference = 'Continue'
        $log  = (& $dilc $case.FullName -o $out --controls $controls --style $style 2>&1 |
                 ForEach-Object { "$_" } | Out-String).Trim()
        $code = $LASTEXITCODE
        $ErrorActionPreference = $prev

        $ok     = $false
        $detail = $log
        $warned = $log -match ': warning: '
        if ($expect -eq 'ok' -or $expect.StartsWith('warning:')) {
            if ($expect -eq 'ok') {
                $ok = ($code -eq 0) -and -not $warned
            } else {
                $want = $expect.Substring(8).Trim()
                $ok = ($code -eq 0) -and $warned -and $log.Contains($want)
            }
            if ($ok -and $clang) {
                $cpp = Join-Path $out ($case.BaseName + '.dil.cpp')
                $r = Test-Syntax $cpp $out
                $ok = $r[0]
                $note = if ($r[1]) { $r[1] }
                        elseif (-not $r[0]) { "clang failed without a word; run it by hand on $cpp" }
                        else { 'generated C++ is clean under clang -Wall -Wextra' }
                $detail = if ($log) { "$log`n$note" } else { $note }
            }
        } else {
            $ok = ($code -ne 0) -and $log.Contains($expect)
        }

        $label = if ($styles.Count -gt 1) { "$($case.Name) [$style]" } else { $case.Name }
        if ($ok) {
            if (-not $Quiet) { Write-Host ("PASS  {0}" -f $label) -ForegroundColor Green }
        } else {
            $failed++
            Write-Host ("FAIL  {0}   (expected: {1})" -f $label, $expect) -ForegroundColor Red
        }
        if ($detail -and (-not $Quiet -or -not $ok)) {
            ($detail -split "`n") | ForEach-Object { Write-Host "      $_" }
        }
        $total++
    }
}

Write-Host ''
if ($failed) { Write-Host "$failed of $total case(s) failed" -ForegroundColor Red }
else         { Write-Host "all $total cases passed" -ForegroundColor Green }
exit $failed
