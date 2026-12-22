<#
.SYNOPSIS
    Complex-text stage T: builds and runs text_dtest.cpp -- the complex path of
    dil_font.cpp (bidi, HarfBuzz shaping, wrapping, eliding, hit-testing) on real
    faces from C:\Windows\Fonts.

.PARAMETER Bidi
    Build with TEXT bidi only (no HarfBuzz): a glyph per character.

.EXAMPLE
    .\tests\text-layout\text-dtest.ps1
    .\tests\text-layout\text-dtest.ps1 -Bidi
#>
[CmdletBinding()]
param([switch] $Quiet, [switch] $Bidi, [string] $TestArgs = '')

$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$here = $PSScriptRoot
$name = if ($Bidi) { 'text-dtest-bidi' } else { 'text-dtest' }
$work = Join-Path $root "build\$name"
New-Item -ItemType Directory -Force -Path $work | Out-Null

$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs = & $vswhere -latest -products * -property installationPath
$vcvars = Join-Path $vs 'VC\Auxiliary\Build\vcvars64.bat'

$exe = Join-Path $work "$name.exe"
$dtest = @('dil_test', 'dil_test_main') | ForEach-Object { Join-Path $root "dil\test\$_.cpp" }
$srcs = @((Join-Path $here 'text_dtest.cpp'),
          (Join-Path $root 'dil\render\dil_font.cpp'), (Join-Path $root 'dil\render\dil_draw.cpp'),
          (Join-Path $root 'dil\render\dil_textcx.cpp'), (Join-Path $root 'dil\render\dil_bidi.cpp'),
          (Join-Path $root 'dil\runtime\dil_log.cpp')) + $dtest
$srcs += @((Join-Path $root 'dil\render\dil_hyphen.cpp'), (Join-Path $root 'dil\render\hyph\dil_hy_en.cpp'),
           (Join-Path $root 'dil\render\hyph\dil_hy_de.cpp'))
$defs = '/DDIL_TEXT_BIDI=1 /DDIL_TEXT_HYPHEN=1'
$inc  = ''
if (-not $Bidi) {
    $defs += ' /DDIL_TEXT_SHAPING=1'
    $inc = "/I$root\dil\third_party\harfbuzz"
    # HarfBuzz is its own object so it is not rebuilt with every edit of the engine.
    $hbObj = Join-Path $work 'dil_harfbuzz.obj'
    $hbSrc = Join-Path $root 'dil\third_party\harfbuzz\dil_harfbuzz.cc'
    $srcs += @()
}

$cl = "cl /nologo /std:c++17 /EHsc /W4 /O2 /utf-8 /D_CRT_SECURE_NO_WARNINGS $defs /I$root $inc " +
      ($srcs -join ' ')
if (-not $Bidi) {
    $hb = "if not exist `"$hbObj`" cl /nologo /c /std:c++17 /EHsc /W1 /O2 /utf-8 /D_CRT_SECURE_NO_WARNINGS /I$root\dil\third_party\harfbuzz `"$hbSrc`" /Fo`"$hbObj`""
    $cl += " `"$hbObj`""
}
$cl += " /Fe$exe /Fo$work\ /link /INCREMENTAL:NO"

$bat = Join-Path $work 'build.bat'
$lines = @('@echo off', "call `"$vcvars`" >nul 2>&1")
if (-not $Bidi) { $lines += $hb }
$lines += $cl
Set-Content -Path $bat -Encoding ASCII -Value $lines
$out = & cmd /c $bat 2>&1
if ($LASTEXITCODE -ne 0) {
    $out | Where-Object { "$_" -match 'error|LNK' } | ForEach-Object { "$_" }
    throw 'the test did not build'
}
$ours = $out | Where-Object { "$_" -match 'warning' -and "$_" -notmatch 'third_party|dil_test|dil_harfbuzz' }
if ($ours -and -not $Quiet) { $ours | ForEach-Object { "$_" } }
if (-not $Quiet) { "built $exe" }

& $exe $TestArgs.Split(' ', [System.StringSplitOptions]::RemoveEmptyEntries) 2>&1 | ForEach-Object { "$_" }
exit $LASTEXITCODE
