<#
.SYNOPSIS
    Sqlsys_conformance_dtest.cpp on the desktop, on the bundled
    engine (3.51) and on SQLite 3.22.0 (Android 9's, as an `SQLITE system`
    app's preview runs).

.DESCRIPTION
    The same suite runs on the phone over Android's own SQLite
    (tests\qry-sqlite-system\devtest); here it shows what the bundled engine says,
    which is what the phone has to say too. Builds into
    build\sqlsys-conformance-{351,322}. The 3.51 object is the one
    tests\net-req\req-build-dilc.ps1 compiles; the 3.22 one is
    qry-322-dtest.ps1's.

.EXAMPLE
    .\tests\qry-sqlite-system\sqlsys-conformance-dtest.ps1
    .\tests\qry-sqlite-system\sqlsys-conformance-dtest.ps1 -Engine 322
#>
[CmdletBinding()]
param([string[]] $Engine = @('351', '322'), [switch] $Quiet)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)

$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs      = & $vswhere -latest -products * -property installationPath
$vcvars  = Join-Path $vs 'VC\Auxiliary\Build\vcvars64.bat'

$engines = @{
    '351' = @{ dir = 'dil\third_party\sqlite';        obj = 'build\dilc-host\sqlite3.obj';      defs = '' }
    '322' = @{ dir = 'dil\third_party\sqlite-3.22.0'; obj = 'build\qry-322-sqlite\sqlite3.obj'; defs = '/DDIL_SQL_322=1' }
}

$failed = 0
foreach ($e in $Engine) {
    $c = $engines[$e]
    if (-not $c) { throw "no engine '$e' (351, 322)" }
    $obj = Join-Path $root $c.obj
    if (-not (Test-Path $obj)) { throw "no ${obj}: run req-build-dilc.ps1 (351) or qry-322-dtest.ps1 (322) once" }
    $work = Join-Path $root "build\sqlsys-conformance-$e"
    New-Item -ItemType Directory -Force -Path $work | Out-Null
    $srcs = @((Join-Path $PSScriptRoot 'sqlsys_conformance_dtest.cpp'),
              (Join-Path $root 'dil\sql\dil_sql.cpp'),
              (Join-Path $root 'dil\runtime\dil_log.cpp'),
              (Join-Path $root 'dil\test\dil_test.cpp'),
              (Join-Path $root 'dil\test\dil_test_main.cpp'))
    $exe = Join-Path $work 'sqlsys-conformance.exe'
    $cl = "cl /nologo /MP /std:c++17 /EHsc /W4 /O2 /utf-8 /D_CRT_SECURE_NO_WARNINGS $($c.defs) " +
          "/I$root /I$(Join-Path $root $c.dir) " + ($srcs -join ' ') + " $obj /Fe$exe /Fo$work\ /link /INCREMENTAL:NO"
    $bat = Join-Path $work 'build.bat'
    Set-Content -Path $bat -Encoding ASCII -Value @('@echo off', "call `"$vcvars`" >nul 2>&1", $cl)
    $out = & cmd /c $bat 2>&1
    if ($LASTEXITCODE -ne 0) {
        $out | Where-Object { "$_" -match 'error' } | ForEach-Object { "$_" }
        "FAIL ${e}: did not build"; $failed++; continue
    }
    $env:SQLSYS_DIR = $work
    $run = & $exe 2>&1 | ForEach-Object { "$_" }
    $code = $LASTEXITCODE
    "== SQLite $e"
    if ($Quiet) { $run | Where-Object { $_ -match '^(FAIL|Totals|   Loc|   Actual|   Expected)' } } else { $run }
    if ($code -ne 0) { $failed++ }
}
exit $failed
