<#
.SYNOPSIS
    builds and runs i18n_catalog_dtest.cpp, which ports
    i18n_catalog_test.cpp onto dil/test's DIL_TEST/EXPECT2: a real
    `dilc --compile-catalog` output (tests\runtime-platform\fr.po) linked in as a
    second translation unit, exactly as an app would link every language it
    ships.

.EXAMPLE
    .\tests\runtime-platform\i18n-catalog-dtest.ps1
#>
[CmdletBinding()]
param([switch] $Quiet, [string] $TestArgs = '')

$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$here = $PSScriptRoot
$work = Join-Path $root 'build\i18n-catalog-dtest'
$gen  = Join-Path $work 'gen'
New-Item -ItemType Directory -Force -Path $gen | Out-Null

$dilc = if ($env:DILC) { $env:DILC } else { Join-Path $root 'build\dilc\bin\dilc.exe' }
if (-not (Test-Path $dilc)) { throw "no dilc at $dilc; build first" }

& $dilc --compile-catalog (Join-Path $here 'fr.po') -o $gen
if ($LASTEXITCODE -ne 0) { throw 'dilc --compile-catalog failed' }

# A plural index out of range is a skipped line with a warning (dilc review
# 2026-11-01): msgstr[-1] wrote before dilc's vector (a segfault), and
# msgstr[2000000000] asked for 64 GB and aborted.
$bad = Join-Path $work 'bad'
New-Item -ItemType Directory -Force -Path $bad | Out-Null
$badPo = Join-Path $bad 'xx.po'
Set-Content -Encoding ascii -Path $badPo -Value @(
    'msgid ""', 'msgstr "Plural-Forms: nplurals=2; plural=(n != 1);\n"', '',
    'msgid "file"', 'msgid_plural "files"', 'msgstr[-1] "x"', '"more"', 'msgstr[2000000000] "y"', 'msgstr[0] "fichier"')
$prev = $ErrorActionPreference
$ErrorActionPreference = 'Continue'
$said = (& $dilc --compile-catalog $badPo -o (Join-Path $bad 'gen') 2>&1 | ForEach-Object { "$_" }) -join "`n"
$code = $LASTEXITCODE
$ErrorActionPreference = $prev
if ($code -ne 0 -or ([regex]::Matches($said, 'is not a plural form')).Count -ne 2) {
    throw "dilc --compile-catalog on out-of-range plural indexes: exit $code`n$said"
}

$exe = Join-Path $work 'i18n-catalog-dtest.exe'

$dtest = @('dil_test', 'dil_test_main') | ForEach-Object { Join-Path $root "dil\test\$_.cpp" }
$srcs  = @((Join-Path $here 'i18n_catalog_dtest.cpp'), (Join-Path $root 'dil\runtime\dil_i18n.cpp'),
           (Join-Path $root 'dil\runtime\dil_log.cpp'), (Join-Path $gen 'fr.catalog.cpp')) + $dtest

$cl = "cl /nologo /MP /std:c++17 /EHsc /W4 /O2 /D_CRT_SECURE_NO_WARNINGS /I$root " +
      ($srcs -join ' ') + " /Fe$exe /Fo$work\ /link /INCREMENTAL:NO"

. (Join-Path $root 'tests\harness\dil-cl.ps1')   # Invoke-DilCl, Get-DilControls: the runtime's objects are shared
$out = Invoke-DilCl $cl -Work $work
if ($LASTEXITCODE -ne 0) {
    $out | Where-Object { "$_" -match 'error' } | ForEach-Object { "$_" }
    throw 'the test did not build'
}
$ours = $out | Where-Object { "$_" -match 'warning' -and "$_" -notmatch 'third_party' }
if ($ours -and -not $Quiet) { $ours | ForEach-Object { "$_" } }
if (-not $Quiet) { "built $exe" }

& $exe $TestArgs.Split(' ', [System.StringSplitOptions]::RemoveEmptyEntries) 2>&1 | ForEach-Object { "$_" }
exit $LASTEXITCODE
