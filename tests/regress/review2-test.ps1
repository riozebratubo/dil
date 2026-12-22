<#
.SYNOPSIS
    Builds and runs the checks for the second 2026-09-23 DIL review's fixes:
    the glyph atlas making room, the picture decode pool, dil::doc against
    hostile markup (long descendant selectors, unclosed tags, deeply nested
    tables) and plural_index(INT_MIN).

.DESCRIPTION
    review2_test.cpp is built against every runtime and render translation
    unit and dil::doc, no GL and no window, like runtime-fixes-test.ps1, into
    build\dil-review. Nothing is deleted afterwards.

.EXAMPLE
    .\tests\regress\review2-test.ps1
#>
[CmdletBinding()]
param([switch] $Quiet)

$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$here = $PSScriptRoot
$work = Join-Path $root 'build\dil-review\review2'
New-Item -ItemType Directory -Force -Path $work | Out-Null

$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs = & $vswhere -latest -products * -property installationPath
$vcvars = Join-Path $vs 'VC\Auxiliary\Build\vcvars64.bat'

$exe = Join-Path $work 'review2_test.exe'

$runtime = Get-ChildItem (Join-Path $root 'dil\runtime') -Filter '*.cpp' |
    Where-Object { $_.Name -notin @('dil_input_dex_none.cpp', 'dil_webp.cpp', 'dil_heif.cpp', 'dil_avif.cpp', 'dil_heic_win32.cpp', 'dil_heic_android.cpp', 'dil_heic_none.cpp', 'dil_heic_dex_none.cpp', 'dil_clipboard_rich.cpp', 'dil_clipboard_mime.cpp', 'dil_reflect.cpp',
                                    'dil_request.cpp', 'dil_document_page.cpp',
                                    # Query names dil::sql::qry
                                    'dil_query.cpp') } |
    ForEach-Object { $_.FullName }
$render  = Get-ChildItem (Join-Path $root 'dil\render') -Filter '*.cpp' | ForEach-Object { $_.FullName }
$doc     = Get-ChildItem (Join-Path $root 'dil\doc') -Filter '*.cpp' | ForEach-Object { $_.FullName }
$support = @((Join-Path $root 'dil\support\dil_desktop.cpp'))
$srcs    = @((Join-Path $here 'review2_test.cpp')) + $runtime + $render + $doc + $support

# A big stack reserve is not given on purpose: the nested-table case has to
# survive the default 1 MB.
$cl = "cl /nologo /std:c++17 /EHsc /W4 /O2 /utf-8 /D_CRT_SECURE_NO_WARNINGS /I$root " +
      ($srcs -join ' ') + " /Fe$exe /Fo$work\ /link /INCREMENTAL:NO opengl32.lib user32.lib"

$bat = Join-Path $work 'build.bat'
Set-Content -Path $bat -Encoding ASCII -Value @('@echo off', "call `"$vcvars`" >nul 2>&1", $cl)
$out = & cmd /c $bat 2>&1
if ($LASTEXITCODE -ne 0) {
    $out | ForEach-Object { "$_" }
    throw 'the test did not build'
}
if (-not $Quiet) { "built $exe" }

# The atlas has a program of its own: dil_font + dil_draw against a dil::gpu
# that hands out texture ids, since a headless dil_gl gives only 0.
$atlas = Join-Path $work 'review2_atlas_test.exe'
$awork = Join-Path $work 'atlas'
New-Item -ItemType Directory -Force -Path $awork | Out-Null
$asrcs = @((Join-Path $here 'review2_atlas_test.cpp'),
           (Join-Path $root 'dil\render\dil_font.cpp'),
           (Join-Path $root 'dil\render\dil_draw.cpp'))
$acl = "cl /nologo /std:c++17 /EHsc /W4 /O2 /utf-8 /D_CRT_SECURE_NO_WARNINGS /I$root " +
       ($asrcs -join ' ') + " /Fe$atlas /Fo$awork\ /link /INCREMENTAL:NO"
$abat = Join-Path $awork 'build.bat'
Set-Content -Path $abat -Encoding ASCII -Value @('@echo off', "call `"$vcvars`" >nul 2>&1", $acl)
$out = & cmd /c $abat 2>&1
if ($LASTEXITCODE -ne 0) {
    $out | ForEach-Object { "$_" }
    throw 'the atlas test did not build'
}

"--- the glyph atlas"
& $atlas 2>&1 | ForEach-Object { "$_" }
$atlasExit = $LASTEXITCODE

"--- the decode pool, dil::doc, plural_index"
& $exe 2>&1 | ForEach-Object { "$_" }
$mainExit = $LASTEXITCODE
exit ($(if ($atlasExit -or $mainExit) { 1 } else { 0 }))
