<#
.SYNOPSIS
    Compiles tests\qry-core\qry_test.qry and qry_fk.qry with
    dilc, then builds and runs qry_unit_dtest.cpp against the generated C++.

.DESCRIPTION
    Two steps, which is the point: dilc turns the .qry files into C++ (and
    checks every query against a schema it builds in its own SQLite), and the
    C++ is compiled and run against the same SQLite. So the test covers the
    compiler's output and the runtime that reads it in one go -- if the emitter
    and dil/sql/dil_sql_qry.h ever disagree, this is where it shows.

    The two files are compiled with --with each other, which is how an app's
    other .qry files' Databases are seen: qry_test.qry has to say which of the
    three Databases each of its queries runs against.

    Pass -Dump to see the resolved qry_test.qry -- every block as it stands
    once `use` has been applied, the SQL of each combination its holes can
    write -- instead of running anything.

.EXAMPLE
    .\tests\qry-core\qry-unit-dtest.ps1
    .\tests\qry-core\qry-unit-dtest.ps1 -Dump
    .\tests\qry-core\qry-unit-dtest.ps1 -TestArgs '-repeat 3 -shuffle'
#>
[CmdletBinding()]
param([switch] $Quiet, [switch] $Dump, [switch] $NoBuildDilc, [string] $TestArgs = '', [string] $DilcExe = '', [string] $WorkDir = '')

$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$here = $PSScriptRoot
$work = if ($WorkDir) { $WorkDir } else { Join-Path $root 'build\qry-unit-test' }
$gen  = Join-Path $work 'gen'
New-Item -ItemType Directory -Force -Path $gen | Out-Null

$dilc = if ($DilcExe) { $DilcExe } else { Join-Path $root 'build\dilc-host\dilc.exe' }
if (-not $NoBuildDilc -and -not $DilcExe) {
    & (Join-Path $root 'tests\net-req\req-build-dilc.ps1') -Quiet:$Quiet
}

$test = Join-Path $here 'qry_test.qry'
$fk   = Join-Path $here 'qry_fk.qry'

if ($Dump) {
    & $dilc --dump-qry $test --with $fk
    exit $LASTEXITCODE
}

& $dilc $test -o $gen --with $fk
if ($LASTEXITCODE -ne 0) { throw 'dilc did not compile qry_test.qry' }
& $dilc $fk -o $gen --with $test
if ($LASTEXITCODE -ne 0) { throw 'dilc did not compile qry_fk.qry' }
if (-not $Quiet) { "dilc wrote $gen\qry_test.qry.h/.cpp and qry_fk.qry.h/.cpp" }

# The least int64 has no C++ literal: `-9223372036854775808` is a minus on an
# unsigned one (C4146 here, a narrowing error in clang's enum). MSVC builds what
# it means anyway, so the text is what is held (dilc review 2026-11-04h).
foreach ($f in @('qry_test.qry.h', 'qry_test.qry.cpp')) {
    if ((Get-Content -Raw (Join-Path $gen $f)) -match '(?<![\w.])-9223372036854775808') {
        throw "$f spells the least int64 as a bare literal"
    }
}
# Int +, -, * and minus go through the wrapping helpers: MSVC wraps the plain
# operators anyway, so the test above passes either way and the text is what
# is held (dilc review 2026-11-04h).
$genText = (Get-Content -Raw (Join-Path $gen 'qry_test.qry.h')) + (Get-Content -Raw (Join-Path $gen 'qry_test.qry.cpp'))
foreach ($h in 'iadd', 'imul', 'ineg') {
    if ($genText -notmatch "::dil::sql::qry::$h\(") { throw "WrapCheck's arithmetic does not go through qry::$h" }
}

$sqliteDir = Join-Path $root 'dil\third_party\sqlite'
$sqliteObj = Join-Path $root 'build\dilc-host\sqlite3.obj'   # req-build-dilc.ps1 made it, with the device's -D list
$exe = Join-Path $work 'qry-unit-dtest.exe'

$dtest = @('dil_test', 'dil_test_main') | ForEach-Object { Join-Path $root "dil\test\$_.cpp" }

$srcs = @(
    (Join-Path $here 'qry_unit_dtest.cpp'),
    (Join-Path $gen  'qry_test.qry.cpp'),
    (Join-Path $gen  'qry_fk.qry.cpp'),
    (Join-Path $root 'dil\sql\dil_sql.cpp'),
    (Join-Path $root 'dil\sql\dil_sql_qry.cpp'),
    (Join-Path $root 'dil\runtime\dil_log.cpp')) + $dtest

$cl = "cl /nologo /MP /std:c++17 /EHsc /W4 /O2 /utf-8 /D_CRT_SECURE_NO_WARNINGS " +
      "/I$root /I$gen /I$sqliteDir " +
      ($srcs -join ' ') + " $sqliteObj /Fe$exe /Fo$work\ /link /INCREMENTAL:NO"

. (Join-Path $root 'tests\harness\dil-cl.ps1')   # Invoke-DilCl, Get-DilControls: the runtime's objects are shared
$out = Invoke-DilCl $cl -Work $work
if ($LASTEXITCODE -ne 0) {
    $out | ForEach-Object { "$_" }
    throw 'the test did not build'
}
$ours = $out | Where-Object { "$_" -match 'warning' -and "$_" -notmatch 'third_party' }
if ($ours -and -not $Quiet) { $ours | ForEach-Object { "$_" } }
if (-not $Quiet) { "built $exe" }

& $exe $TestArgs.Split(' ', [System.StringSplitOptions]::RemoveEmptyEntries) 2>&1 | ForEach-Object { "$_" }
exit $LASTEXITCODE
