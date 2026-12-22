<#
.SYNOPSIS
    Builds and runs theme_role_test.cpp: dil::color::theme_role's kept schemes
    (dil/color/dil_dynamic_color.cpp) -- Themes with other inputs read in turn
    each get their own scheme's colours, without a scheme made per role.

.EXAMPLE
    .\tests\runtime-platform\theme-role-test.ps1
#>
[CmdletBinding()]
param([switch] $Quiet)

$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$here = $PSScriptRoot
$work = Join-Path $root 'build\theme-role-test'
New-Item -ItemType Directory -Force -Path $work | Out-Null

$exe    = Join-Path $work 'theme-role-test.exe'
$mcuCpp = Get-ChildItem (Join-Path $root 'dil\third_party\mcu') -Recurse -Filter *.cc | ForEach-Object FullName
$srcs   = @(
    (Join-Path $here 'theme_role_test.cpp'),
    (Join-Path $root 'dil\color\dil_dynamic_color.cpp'),
    (Join-Path $root 'dil\runtime\dil_screen.cpp')) + $mcuCpp
$cl = "cl /nologo /std:c++17 /EHsc /O2 /utf-8 /D_CRT_SECURE_NO_WARNINGS /I$root " +
      ($srcs -join ' ') + " /Fe$exe /Fo$work\ /link /INCREMENTAL:NO"

. (Join-Path $root 'tests\harness\dil-cl.ps1')
$out = Invoke-DilCl $cl -Work $work
if ($LASTEXITCODE -ne 0) {
    $out | Where-Object { "$_" -match 'error|LNK' } | ForEach-Object { "$_" }
    throw 'the test did not build'
}
if (-not $Quiet) { "built $exe" }

& $exe 2>&1 | ForEach-Object { "$_" }
exit $LASTEXITCODE
