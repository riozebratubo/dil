# Builds and runs v8's animation runtime test: every easing curve against the reference's
# formulas, and the animation elements' clock.
#
#   tests\runtime-anim-states\anim-elements-test.ps1 [-Quiet]
#
# Scratch output goes to build\anim-elements-test.
[CmdletBinding()]
param([switch]$Quiet)

$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$here = $PSScriptRoot
$work = Join-Path $root 'build\anim-elements-test'
New-Item -ItemType Directory -Force -Path $work | Out-Null

$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs = & $vswhere -latest -products * -property installationPath
$vcvars = Join-Path $vs 'VC\Auxiliary\Build\vcvars64.bat'

$exe  = Join-Path $work 'anim-elements-test.exe'
$srcs = @(Join-Path $here 'anim-elements-test.cpp') +
        (@('dil_easing', 'dil_animation', 'dil_anim_group', 'dil_anim_property', 'dil_anim_action',
           'dil_anim_spring', 'dil_anim_smoothed', 'dil_behavior', 'dil_anim') |
         ForEach-Object { Join-Path $root "dil\runtime\$_.cpp" })

$cl = "cl /nologo /std:c++17 /EHsc /W4 /WX /O2 /D_CRT_SECURE_NO_WARNINGS /I$root " +
      ($srcs -join ' ') + " /Fe$exe /Fo$work\ /link /INCREMENTAL:NO"

$bat = Join-Path $work 'build.bat'
Set-Content -Path $bat -Encoding ASCII -Value @('@echo off', "call `"$vcvars`" >nul 2>&1", $cl)
$out = & cmd /c $bat 2>&1
if ($LASTEXITCODE -ne 0) {
    $out | ForEach-Object { "$_" }
    throw 'the test did not build'
}
if (-not $Quiet) { $out | ForEach-Object { "$_" } }

& $exe 2>&1 | ForEach-Object { "$_" }
exit $LASTEXITCODE
