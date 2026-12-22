<#
.SYNOPSIS
    Compiles tests\qry-entities\qry_entities.qry with dilc,
    checks --dump-qry, the cases the C++ compiler must refuse (neg\), a syntax
    pass with the NDK's clang, then builds and runs qry_entities_dtest.cpp.

.EXAMPLE
    .\tests\qry-entities\qry-entities-dtest.ps1
    .\tests\qry-entities\qry-entities-dtest.ps1 -Dump
    .\tests\qry-entities\qry-entities-dtest.ps1 -NoBuildDilc -SkipNeg
#>
[CmdletBinding()]
param([switch] $Quiet, [switch] $Dump, [switch] $NoBuildDilc, [switch] $SkipNeg, [switch] $SkipClang,
      [switch] $Bless, [string] $TestArgs = '')

# The queries whose --dump-qry sections are held to golden\<name>.txt.
$GoldenQueries = @('ByPosition', 'ByName', 'ProfileFirst', 'AddCamel', 'ListBoxed', 'AddMany', 'Settings', 'Users')

$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$here = $PSScriptRoot
$work = Join-Path $root 'build\qry-entities-test'
$gen  = Join-Path $work 'gen'
New-Item -ItemType Directory -Force -Path $gen | Out-Null

$dilc = Join-Path $root 'build\dilc-host\dilc.exe'
if (-not $NoBuildDilc) {
    & (Join-Path $root 'tests\net-req\req-build-dilc.ps1') -Quiet | Out-Null
}

$qry = Join-Path $here 'qry_entities.qry'
if ($Dump) {
    & $dilc --dump-qry $qry
    exit $LASTEXITCODE
}

$ErrorActionPreference = 'Continue'
$warn = & $dilc $qry -o $gen 2>&1 | ForEach-Object { "$_" }
$ErrorActionPreference = 'Stop'
if ($LASTEXITCODE -ne 0) { Write-Host ($warn -join "`n"); throw 'dilc did not compile qry_entities.qry' }

# ---- what --dump-qry says ------------------------------------------------------
$dumpText = (& $dilc --dump-qry $qry 2>&1 | ForEach-Object { "$_" }) -join "`n"
function Query-Section([string] $name) {
    $m = [regex]::Match($dumpText, "(?ms)^query [\w.]*\b$name\b.*?^\}")
    if (-not $m.Success) { throw "no query $name in the dump" }
    $m.Value
}
$expectFile = Join-Path $here 'dump_expect.ps1'
$expect = if (Test-Path $expectFile) { & $expectFile } else { @() }
$bad = 0
foreach ($e in $expect) {
    $s = Query-Section $e.q
    if ($e.has -and $s -notmatch [regex]::Escape($e.has)) { "FAIL dump: $($e.q) should say '$($e.has)'"; $bad++ }
    if ($e.none -and $s -match [regex]::Escape($e.none)) { "FAIL dump: $($e.q) should not say '$($e.none)'"; $bad++ }
}
if ($bad) { Write-Host $dumpText; throw "$bad line(s) in --dump-qry are not what qry_entities.qry is meant to show" }
if (-not $Quiet) { "dump: $($expect.Count) lines as expected" }

# Goldens: golden\<Query>.txt is that query's whole section of the dump.
# -Bless rewrites them from what dilc says now.
$goldDir = Join-Path $here 'golden'
New-Item -ItemType Directory -Force -Path $goldDir | Out-Null
$gbad = 0
foreach ($q in $GoldenQueries) {
    $g = Join-Path $goldDir "$q.txt"
    $now = (Query-Section $q) -replace "`r", ''
    if ($Bless -or -not (Test-Path $g)) { [IO.File]::WriteAllText($g, $now + "`n"); continue }
    $want = ([IO.File]::ReadAllText($g) -replace "`r", '').TrimEnd("`n")
    if ($want -ne $now) { Write-Host "FAIL golden: $q differs`n--- want`n$want`n--- got`n$now"; $gbad++ }
}
if ($gbad) { throw "$gbad dump golden(s) differ (re-run with -Bless if the change is meant)" }
if (-not $Quiet) { "goldens: $($GoldenQueries.Count) dump sections as expected" }

# ---- the toolchain -------------------------------------------------------------
$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs      = & $vswhere -latest -products * -property installationPath
$vcvars  = Join-Path $vs 'VC\Auxiliary\Build\vcvars64.bat'
$sqliteDir = Join-Path $root 'dil\third_party\sqlite'

function Invoke-Cl([string] $tag, [string] $args_) {
    $bat = Join-Path $work "$tag.bat"
    Set-Content -Path $bat -Encoding ASCII -Value @('@echo off', "call `"$vcvars`" >nul 2>&1", "cl $args_")
    $o = & cmd /c $bat 2>&1 | ForEach-Object { "$_" }
    return @{ code = $LASTEXITCODE; out = ($o -join "`n") }
}

# ---- what must not compile -----------------------------------------------------
if (-not $SkipNeg) {
    $neg = @(
        @{ f = 'neg_two_setters.qry'; want = 'two setters for the member `user_id`, set_user_id() and setUserId()' },
        @{ f = 'neg_two_getters.qry'; want = 'two getters for the member `user_id`' },
        @{ f = 'neg_no_member.qry';   want = 'which a `map` line names' }
    )
    $negDir = Join-Path $work 'neg'
    New-Item -ItemType Directory -Force -Path $negDir | Out-Null
    $nbad = 0
    foreach ($n in $neg) {
        $src = Join-Path $here "neg\$($n.f)"
        & $dilc $src -o $negDir 2>&1 | Out-Null
        if ($LASTEXITCODE -ne 0) { Write-Host "FAIL neg: dilc refused $($n.f) (the C++ compiler is the one to)"; $nbad++; continue }
        $cpp = Join-Path $negDir "$($n.f).cpp"
        $r = Invoke-Cl 'neg' "/nologo /c /std:c++17 /EHsc /utf-8 /I$root /I$negDir /I$here\neg /I$sqliteDir $cpp /Fo$negDir\"
        if ($r.code -eq 0) { Write-Host "FAIL neg: $($n.f) compiled"; $nbad++; continue }
        if ($r.out -notmatch [regex]::Escape($n.want)) { Write-Host "FAIL neg: $($n.f) did not say: $($n.want)"; Write-Host $r.out; $nbad++; continue }
        if (-not $Quiet) { "neg: $($n.f) refused as expected" }
    }
    if ($nbad) { throw "$nbad case(s) the compiler must refuse" }
}

# ---- the NDK's clang over the generated code -----------------------------------
if (-not $SkipClang) {
    $sdk = if ($env:ANDROID_SDK_ROOT) { $env:ANDROID_SDK_ROOT } elseif ($env:ANDROID_HOME) { $env:ANDROID_HOME } else { Join-Path $env:LOCALAPPDATA 'Android\Sdk' }
    $ndk = Get-ChildItem (Join-Path $sdk 'ndk') -Directory | Sort-Object { [version]$_.Name } | Select-Object -Last 1
    $clang = Join-Path $ndk.FullName 'toolchains\llvm\prebuilt\windows-x86_64\bin\clang++.exe'
    foreach ($f in @((Join-Path $gen 'qry_entities.qry.cpp'), (Join-Path $here 'qry_entities_dtest.cpp'))) {
        $diag = (& $clang --target=aarch64-linux-android26 -fsyntax-only -std=c++17 -Wall -Wextra "-I$root" "-I$gen" "-I$here" "-I$sqliteDir" $f 2>&1 | Out-String).Trim()
        if ($LASTEXITCODE) { Write-Host $diag; throw "NDK clang rejected $f" }
        if ($diag) { $diag }
    }
    if (-not $Quiet) { 'NDK clang: generated code and test ok' }
}

# ---- build and run ---------------------------------------------------------------
$sqliteObj = Join-Path $root 'build\dilc-host\sqlite3.obj'
$exe = Join-Path $work 'qry-entities-dtest.exe'
$dtest = @('dil_test', 'dil_test_main', 'dil_test_loop', 'dil_test_host') | ForEach-Object { Join-Path $root "dil\test\$_.cpp" }
$srcs = @(
    (Join-Path $here 'qry_entities_dtest.cpp'),
    (Join-Path $gen  'qry_entities.qry.cpp'),
    (Join-Path $root 'dil\sql\dil_sql.cpp'),
    (Join-Path $root 'dil\sql\dil_sql_qry.cpp'),
    (Join-Path $root 'dil\sql\dil_sql_qry_async.cpp'),
    (Join-Path $root 'dil\runtime\dil_after.cpp'),
    (Join-Path $root 'dil\runtime\dil_log.cpp')) + $dtest
$r = Invoke-Cl 'build' ("/nologo /MP /std:c++17 /EHsc /W4 /O2 /utf-8 /D_CRT_SECURE_NO_WARNINGS " +
      "/I$root /I$gen /I$here /I$sqliteDir " + ($srcs -join ' ') + " $sqliteObj /Fe$exe /Fo$work\ /link /INCREMENTAL:NO")
if ($r.code -ne 0) { Write-Host (($r.out -split "`n" | Where-Object { $_ -match "error" }) -join "`n"); throw 'the test did not build' }
$w = $r.out -split "`n" | Where-Object { $_ -match 'warning' -and $_ -notmatch 'third_party' }
if ($w) { $w }
if (-not $Quiet) { "built $exe" }

Push-Location $root
try {
    & $exe $TestArgs.Split(' ', [System.StringSplitOptions]::RemoveEmptyEntries) 2>&1 | ForEach-Object { "$_" }
    $code = $LASTEXITCODE
} finally { Pop-Location }
exit $code
