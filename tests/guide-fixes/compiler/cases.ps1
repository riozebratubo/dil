<#
.SYNOPSIS
    The 2026-10-19 guide-bug fixes' regression cases, over the dilc the last
    build made. Runs dilc on every tests\guide-fixes\compiler\cases\*.dil.
    A case's first line says what must happen:

        // expect: ok             dilc succeeds without a warning, and the C++ it
                                  wrote is then syntax-checked with the NDK's
                                  clang for arm64 (-fsyntax-only: nothing is
                                  produced); a clang warning counts as a failure
        // expect: warning: <t>   dilc succeeds, prints a warning containing <t>,
                                  and the C++ is syntax-checked as for ok
        // expect: <text>         dilc fails, and <text> is part of what it prints

    Files under cases\lib\ are helpers a case imports, not cases themselves.
    Builds nothing: dilc must already exist, from build.ps1 or preview.ps1.
    Generated files go to build\fix1019-compiler-cases\.

.EXAMPLE
    .\tests\guide-fixes\compiler\cases.ps1
    .\tests\guide-fixes\compiler\cases.ps1 -Quiet
    .\tests\guide-fixes\compiler\cases.ps1 -Filter package
#>
[CmdletBinding()]
param(
    [string] $Dilc = 'build\dilc\bin\dilc.exe',
    [switch] $NoSyntaxCheck,

    # Only cases whose file name contains this.
    [string] $Filter = '',

    # Print only what failed, and the count. Everything passing is one line.
    [switch] $Quiet
)

$ErrorActionPreference = 'Stop'
$root = Split-Path (Split-Path (Split-Path $PSScriptRoot -Parent) -Parent) -Parent
$dilc = Join-Path $root $Dilc
if (-not (Test-Path $dilc)) { throw "no dilc at $dilc; build first" }

$out = Join-Path $root 'build\fix1019-compiler-cases'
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
# writes `TableView { }` gets table_view.dil.h included for it.
& (Join-Path $root 'tests\controls-core\gen-controls.ps1') -Dilc $dilc -Out $out
# A case with flags gets its own directory, with the controls generated with
# the same flags (an --accessibility case needs accessible controls).
$flagOuts = @{}

# cases\lib\ holds components the cases import: dilc writes only the file it
# is given, so their headers are made here, once per output directory.
function Add-Libs([string] $dir, [string[]] $flags) {
    foreach ($lib in Get-ChildItem (Join-Path $PSScriptRoot 'cases\lib') -Filter *.dil -ErrorAction SilentlyContinue) {
        $prevLib = $ErrorActionPreference
        $ErrorActionPreference = 'Continue'
        $libLog = (& $dilc $lib.FullName -o $dir @flags 2>&1 | ForEach-Object { "$_" } | Out-String).Trim()
        $libCode = $LASTEXITCODE
        $ErrorActionPreference = $prevLib
        if ($libCode -ne 0) { throw "dilc failed on $($lib.FullName):`n$libLog" }
    }
}
Add-Libs $out @()

function Get-OutFor([string[]] $flags) {
    if (-not $flags -or $flags.Count -eq 0) { return $out }
    $key = ($flags -join ' ')
    if (-not $flagOuts.ContainsKey($key)) {
        $dir = $out + '-' + (($key -replace '[^a-zA-Z0-9]+', '-').Trim('-'))
        & (Join-Path $root 'tests\controls-core\gen-controls.ps1') -Dilc $dilc -Out $dir -Extra $flags
        Add-Libs $dir $flags
        $flagOuts[$key] = $dir
    }
    return $flagOuts[$key]
}

function Test-Syntax([string] $cpp, [string] $inc) {
    $prev = $ErrorActionPreference
    $ErrorActionPreference = 'Continue'
    $diag = (& $clang --target=aarch64-linux-android24 -fsyntax-only -std=c++17 `
                -fno-exceptions -fno-rtti -Wall -Wextra `
                "-I$root" "-I$inc" `
                $cpp 2>&1 | ForEach-Object { "$_" } | Out-String).Trim()
    $code = $LASTEXITCODE
    $ErrorActionPreference = $prev
    $clean = ($code -eq 0) -and ($diag -eq '')
    return @($clean, $diag)
}

$failed = 0
$total = 0
foreach ($case in Get-ChildItem (Join-Path $PSScriptRoot 'cases') -Filter *.dil | Sort-Object Name) {
    if ($Filter -and -not $case.Name.Contains($Filter)) { continue }
    # cases\ also holds the review round's probe FIXTURES (lint_*, fmt_*, ...),
    # which have no expect line and are driven by the tool_* scripts instead.
    $first = Get-Content $case.FullName -TotalCount 1
    if (-not ($first -is [string]) -or $first -notmatch '^//\s*expect:') { continue }
    $expect = ($first -replace '^//\s*expect:\s*', '').Trim()
    # An optional second line `// flags: --accessibility ...` adds dilc options.
    $second = Get-Content $case.FullName -TotalCount 2 | Select-Object -Skip 1
    $flags = @()
    if (($second -is [string]) -and $second -match '^//\s*flags:\s*(.*)$') {
        $flags = @($Matches[1].Trim() -split '\s+' | Where-Object { $_ })
    }

    $prev = $ErrorActionPreference
    $ErrorActionPreference = 'Continue'
    $caseOut = Get-OutFor $flags
    $log  = (& $dilc $case.FullName -o $caseOut @flags 2>&1 | ForEach-Object { "$_" } | Out-String).Trim()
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
            $cpp = Join-Path $caseOut ($case.BaseName + '.dil.cpp')
            $r = Test-Syntax $cpp $caseOut
            $ok = $r[0]
            $note = if ($r[1]) { $r[1] }
                    elseif (-not $r[0]) { "clang failed without a word; run it by hand on $cpp" }
                    else { 'generated C++ is clean under clang -Wall -Wextra' }
            $detail = if ($log) { "$log`n$note" } else { $note }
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
