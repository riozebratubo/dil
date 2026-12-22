<#
.SYNOPSIS
    Builds and runs the checks for the 2026-09-23 DIL review's runtime fixes
    that no other suite reaches (popup Back order, settings writes, reals in
    strings).

.DESCRIPTION
    runtime_fixes_test.cpp is built against every runtime translation unit, no
    GL and no window, as an app's suite is, into
    build\dil-review. Nothing is deleted afterwards.

.EXAMPLE
    .\tests\regress\runtime-fixes-test.ps1
#>
[CmdletBinding()]
param([switch] $Quiet)

$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$here = $PSScriptRoot
$work = Join-Path $root 'build\dil-review'
New-Item -ItemType Directory -Force -Path $work | Out-Null

$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs = & $vswhere -latest -products * -property installationPath
$vcvars = Join-Path $vs 'VC\Auxiliary\Build\vcvars64.bat'

$exe = Join-Path $work 'runtime_fixes_test.exe'

# Every runtime translation unit but the ones that pull in what this test has
# none of (see tests\runtime-visuals\async-test.ps1).
$runtime = Get-ChildItem (Join-Path $root 'dil\runtime') -Filter '*.cpp' |
    Where-Object { $_.Name -notin @('dil_input_dex_none.cpp', 'dil_webp.cpp', 'dil_heif.cpp', 'dil_avif.cpp', 'dil_heic_win32.cpp', 'dil_heic_android.cpp', 'dil_heic_none.cpp', 'dil_heic_dex_none.cpp', 'dil_clipboard_rich.cpp', 'dil_clipboard_mime.cpp', 'dil_reflect.cpp',
                                    'dil_request.cpp', 'dil_document_page.cpp',
                                    # Query names dil::sql::qry
                                    'dil_query.cpp') } |
    ForEach-Object { $_.FullName }
$render  = Get-ChildItem (Join-Path $root 'dil\render') -Filter '*.cpp' | ForEach-Object { $_.FullName }
$support = @((Join-Path $root 'dil\support\dil_desktop.cpp'))
$srcs    = @((Join-Path $here 'runtime_fixes_test.cpp')) + $runtime + $render + $support

$cl = "cl /nologo /std:c++17 /EHsc /W4 /O2 /D_CRT_SECURE_NO_WARNINGS /I$root " +
      ($srcs -join ' ') + " /Fe$exe /Fo$work\ /link /INCREMENTAL:NO opengl32.lib user32.lib"

$bat = Join-Path $work 'build.bat'
Set-Content -Path $bat -Encoding ASCII -Value @('@echo off', "call `"$vcvars`" >nul 2>&1", $cl)
$out = & cmd /c $bat 2>&1
if ($LASTEXITCODE -ne 0) {
    $out | ForEach-Object { "$_" }
    throw 'the test did not build'
}
if (-not $Quiet) { "built $exe" }

& $exe $work 2>&1 | ForEach-Object { "$_" }
exit $LASTEXITCODE
