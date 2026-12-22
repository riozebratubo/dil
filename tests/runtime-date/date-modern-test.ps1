<#
.SYNOPSIS
    Builds and runs tests\runtime-date\date-modern-test.cpp: dil_date's time zones,
    parsing, relative time, the fixed formats and the arithmetic, against node's ICU
    (oracle.txt) and the reference 6.12. Run twice: on tzdata-mini (Android's tzdata format,
    TZif inside: what Android, Linux and macOS read) and on the system's own zones
    (Windows' icu.dll). Scratch output goes to build\date-modern-test.

    oracle.txt is made by `node tests\runtime-date\oracle.js`, tzdata-mini by
    make-mini-tzdata.py from a phone's tzdata.
#>
$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$work = Join-Path $root 'build\date-modern-test'
New-Item -ItemType Directory -Force -Path $work | Out-Null

$exe  = Join-Path $work 'date-modern-test.exe'
$rt   = Join-Path $root 'dil\runtime'
$srcs = @(
    (Join-Path $PSScriptRoot 'date-modern-test.cpp'),
    "$rt\dil_date.cpp", "$rt\dil_date_zone.cpp", "$rt\dil_date_parse.cpp", "$rt\dil_date_relative.cpp",
    "$rt\dil_i18n.cpp", "$rt\dil_screen.cpp", "$rt\dil_unicode.cpp",
    # Four CLDR locales, as an app's LOCALES would link them: their relative time,
    # plural rules (Russian's and Polish's few/many, Arabic's six) and names.
    "$rt\locale\dil_loc_ru.cpp", "$rt\locale\dil_loc_ar.cpp", "$rt\locale\dil_loc_ar_EG.cpp",
    "$rt\locale\dil_loc_pl.cpp", "$rt\locale\dil_loc_ja.cpp"
)
$cl = "cl /nologo /std:c++17 /EHsc /W4 /utf-8 /I$root " + ($srcs -join ' ') + " /Fe$exe /Fo$work\ /link /INCREMENTAL:NO"

. (Join-Path $root 'tests\harness\dil-cl.ps1')   # Invoke-DilCl: the runtime's objects are shared
$out = Invoke-DilCl $cl -Work $work
if ($LASTEXITCODE -ne 0) {
    $out | ForEach-Object { "$_" }
    throw 'the test did not build'
}
$out | Where-Object { "$_" -match 'warning' } | ForEach-Object { "$_" }

$oracle = Join-Path $PSScriptRoot 'oracle.txt'
$failed = 0
& $exe $oracle (Join-Path $PSScriptRoot 'tzdata-mini') 2>&1 | ForEach-Object { "$_" }
if ($LASTEXITCODE -ne 0) { $failed = 1 }
& $exe $oracle 'system' 2>&1 | ForEach-Object { "$_" }
if ($LASTEXITCODE -ne 0) { $failed = 1 }
exit $failed
