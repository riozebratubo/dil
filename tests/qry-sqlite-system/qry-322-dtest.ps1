<#
.SYNOPSIS
    The .qry desktop suites again, as an app built `SQLITE system`
    is checked and previewed -- dilc --sqlite android, the runtime built with
    DIL_SQL_322=1, linked to SQLite 3.22.0 (Android 9's) with Android 9's
    -D list (dil\sql\sqlite322_defines.txt).

.DESCRIPTION
    The same test sources and .qry files as tests\qry-core\qry-{gen,map,async}-dtest.ps1,
    so every generated upsert runs in its 3.22 form (UPDATE, then INSERT when
    nothing changed; or INSERT ... WHERE NOT EXISTS) against a real 3.22 and has
    to say what the bundled form says; and `upsert` (sqlsys_upsert.qry here),
    hand-written upserts dilc rewrites. qry-unit is not run: qry_test.qry uses
    RETURNING and app-registered functions on purpose, which 3.22 and Android's
    engine refuse (that refusal is checked by sqlsys-dilc-errors.ps1).

    -Bundled runs the same suites as written, on the bundled engine (3.51):
    the answers the 3.22 build has to match.

    Builds into build\qry-322-<suite> (build\qry-351-<suite> with -Bundled).
    Needs build\dilc-host\dilc.exe (tests\net-req\req-build-dilc.ps1 builds it
    unless -NoBuildDilc).

.EXAMPLE
    .\tests\qry-sqlite-system\qry-322-dtest.ps1
    .\tests\qry-sqlite-system\qry-322-dtest.ps1 -Suite upsert -Bundled
#>
[CmdletBinding()]
param([string[]] $Suite = @('gen', 'map', 'async', 'upsert'), [switch] $Quiet, [switch] $NoBuildDilc,
      [switch] $Bundled)

$ErrorActionPreference = 'Stop'
$Suite = @($Suite | ForEach-Object { $_ -split ',' } | Where-Object { $_ })

$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$qdir = Join-Path $root 'tests\qry-core'
$dilc = Join-Path $root 'build\dilc-host\dilc.exe'
if (-not $NoBuildDilc) {
    & (Join-Path $root 'tests\net-req\req-build-dilc.ps1') -Quiet:$Quiet
    if ($LASTEXITCODE -ne 0) { throw 'dilc did not build' }
}

$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs      = & $vswhere -latest -products * -property installationPath
$vcvars  = Join-Path $vs 'VC\Auxiliary\Build\vcvars64.bat'

# SQLite 3.22.0 as it is, by its own names (nothing else is linked beside it here).
$sqliteDir = Join-Path $root 'dil\third_party\sqlite-3.22.0'
if (-not (Test-Path (Join-Path $sqliteDir 'sqlite3.c'))) { throw "no SQLite 3.22.0 in $sqliteDir (req-build-dilc.ps1 fetches it)" }
$shared  = Join-Path $root 'build\qry-322-sqlite'
New-Item -ItemType Directory -Force -Path $shared | Out-Null
$sqliteObj = Join-Path $shared 'sqlite3.obj'
$defines   = Join-Path $root 'dil\sql\sqlite322_defines.txt'
if (-not (Test-Path $sqliteObj) -or (Get-Item $sqliteObj).LastWriteTime -lt (Get-Item $defines).LastWriteTime) {
    if (-not $Quiet) { 'compiling SQLite 3.22.0 (a minute, once)...' }
    $defs = Get-Content $defines | ForEach-Object { ($_ -replace '#.*$', '').Trim() } | Where-Object { $_ } |
        ForEach-Object { "/D$_" }
    $bat = Join-Path $shared 'build.bat'
    Set-Content -Path $bat -Encoding ASCII -Value @('@echo off', "call `"$vcvars`" >nul 2>&1",
        "cl /nologo /c /O2 /w $($defs -join ' ') /Fo$sqliteObj $(Join-Path $sqliteDir 'sqlite3.c')")
    $o = & cmd /c $bat 2>&1
    if ($LASTEXITCODE -ne 0) { $o | ForEach-Object { "$_" }; throw 'SQLite 3.22.0 did not build' }
}

$suites = @{
    gen    = @{ qry = 'qry_gen.qry';   test = 'qry_gen_dtest.cpp';   extra = @(); dtest = @('dil_test', 'dil_test_main') }
    map    = @{ qry = 'qry_map.qry';   test = 'qry_map_dtest.cpp';   extra = @(); dtest = @('dil_test', 'dil_test_main') }
    async  = @{ qry = 'qry_async.qry'; test = 'qry_async_dtest.cpp';
                extra = @('dil\sql\dil_sql_qry_async.cpp', 'dil\runtime\dil_after.cpp')
                dtest = @('dil_test', 'dil_test_main', 'dil_test_loop', 'dil_test_host') }
    # Hand-written upserts, which dilc rewrites for 3.22 (here, in tests\qry-sqlite-system).
    upsert = @{ qry = 'sqlsys_upsert.qry'; test = 'sqlsys_upsert_dtest.cpp'; extra = @()
                dtest = @('dil_test', 'dil_test_main'); dir = $PSScriptRoot }
}

$tag    = if ($Bundled) { '351' } else { '322' }
$engine = if ($Bundled) { 'bundled' } else { 'android' }
$def    = if ($Bundled) { '' } else { '/DDIL_SQL_322=1' }
$inc    = if ($Bundled) { Join-Path $root 'dil\third_party\sqlite' } else { $sqliteDir }
$obj    = if ($Bundled) { Join-Path $root 'build\dilc-host\sqlite3.obj' } else { $sqliteObj }

$failed = 0
foreach ($name in $Suite) {
    $s = $suites[$name]
    if (-not $s) { throw "no suite '$name' (gen, map, async, upsert)" }
    $sdir = if ($s.dir) { $s.dir } else { $qdir }
    $work = Join-Path $root "build\qry-$tag-$name"
    $gen  = Join-Path $work 'gen'
    New-Item -ItemType Directory -Force -Path $gen | Out-Null

    & $dilc (Join-Path $sdir $s.qry) -o $gen --sqlite $engine
    if ($LASTEXITCODE -ne 0) { "FAIL ${name}: dilc --sqlite $engine refused $($s.qry)"; $failed++; continue }

    $srcs = @((Join-Path $sdir $s.test), (Join-Path $gen "$($s.qry).cpp"),
              (Join-Path $root 'dil\sql\dil_sql.cpp'), (Join-Path $root 'dil\sql\dil_sql_qry.cpp'),
              (Join-Path $root 'dil\runtime\dil_log.cpp'))
    $srcs += $s.extra | ForEach-Object { Join-Path $root $_ }
    $srcs += $s.dtest | ForEach-Object { Join-Path $root "dil\test\$_.cpp" }
    $exe = Join-Path $work "qry-$tag-$name.exe"
    $cl = "cl /nologo /MP /std:c++17 /EHsc /W4 /O2 /utf-8 /D_CRT_SECURE_NO_WARNINGS $def " +
          "/I$root /I$gen /I$sdir /I$qdir /I$inc " + ($srcs -join ' ') + " $obj /Fe$exe /Fo$work\ /link /INCREMENTAL:NO"
    $bat = Join-Path $work 'build.bat'
    Set-Content -Path $bat -Encoding ASCII -Value @('@echo off', "call `"$vcvars`" >nul 2>&1", $cl)
    $out = & cmd /c $bat 2>&1
    if ($LASTEXITCODE -ne 0) {
        $out | Where-Object { "$_" -match 'error' } | ForEach-Object { "$_" }
        "FAIL ${name}: did not build"; $failed++; continue
    }
    $run = & $exe 2>&1 | ForEach-Object { "$_" }
    $code = $LASTEXITCODE
    if ($Quiet) { "== $name ($tag)"; $run | Where-Object { $_ -match '^(FAIL|Totals|   )' } } else { $run }
    if ($code -ne 0) { $failed++ }
}
exit $failed
