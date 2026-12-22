<#
.SYNOPSIS
    Builds and runs kern_dtest.cpp: pair kerning in dil_font.cpp -- which table
    a face's pairs come from, and that measuring, wrapping, eliding, drawing,
    hit-testing, the complex path and an editor's sums all kern alike -- on the
    repository's own Open Sans and Roboto Flex.

.PARAMETER Shaping
    Build with TEXT shaping (HarfBuzz) as well; by default TEXT bidi only, so
    the complex path is DIL's own glyph per character.

.EXAMPLE
    .\tests\text-layout\kern-dtest.ps1
    .\tests\text-layout\kern-dtest.ps1 -Shaping
#>
[CmdletBinding()]
param([switch] $Quiet, [switch] $Shaping, [string] $TestArgs = '')

$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$here = $PSScriptRoot
$name = if ($Shaping) { 'kern-dtest-shaping' } else { 'kern-dtest' }
$work = Join-Path $root "build\$name"
New-Item -ItemType Directory -Force -Path $work | Out-Null

$exe = Join-Path $work "$name.exe"
$dtest = @('dil_test', 'dil_test_main') | ForEach-Object { Join-Path $root "dil\test\$_.cpp" }
$srcs = @((Join-Path $here 'kern_dtest.cpp'),
          (Join-Path $root 'dil\render\dil_font.cpp'), (Join-Path $root 'dil\render\dil_draw.cpp'),
          (Join-Path $root 'dil\render\dil_textcx.cpp'), (Join-Path $root 'dil\render\dil_bidi.cpp'),
          (Join-Path $root 'dil\runtime\dil_log.cpp')) + $dtest
$srcs += @((Join-Path $root 'dil\render\dil_hyphen.cpp'), (Join-Path $root 'dil\render\hyph\dil_hy_en.cpp'),
           (Join-Path $root 'dil\render\hyph\dil_hy_de.cpp'))
$defs = '/DDIL_TEXT_BIDI=1 /DDIL_TEXT_HYPHEN=1'
$inc  = ''
if ($Shaping) {
    $defs += ' /DDIL_TEXT_SHAPING=1'
    $inc = "/I$root\dil\third_party\harfbuzz"
    # HarfBuzz is a source like the others: tests\harness\dil-cl.ps1 builds it
    # once and keeps it, so it is not rebuilt with every edit of the engine.
    $srcs += Join-Path $root 'dil\third_party\harfbuzz\dil_harfbuzz.cc'
}

$cl = "cl /nologo /std:c++17 /EHsc /W4 /O2 /utf-8 /D_CRT_SECURE_NO_WARNINGS $defs /I$root $inc " +
      ($srcs -join ' ') + " /Fe$exe /Fo$work\ /link /INCREMENTAL:NO"

. (Join-Path $root 'tests\harness\dil-cl.ps1')   # Invoke-DilCl: the runtime's objects are shared
$out = Invoke-DilCl $cl -Work $work
if ($LASTEXITCODE -ne 0) {
    $out | Where-Object { "$_" -match 'error|LNK' } | ForEach-Object { "$_" }
    throw 'the test did not build'
}
$ours = $out | Where-Object { "$_" -match 'warning' -and "$_" -notmatch 'third_party|dil_test|dil_harfbuzz' }
if ($ours -and -not $Quiet) { $ours | ForEach-Object { "$_" } }
if (-not $Quiet) { "built $exe" }

& $exe $TestArgs.Split(' ', [System.StringSplitOptions]::RemoveEmptyEntries) 2>&1 | ForEach-Object { "$_" }
exit $LASTEXITCODE
