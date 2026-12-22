<#
.SYNOPSIS
    Builds and runs pick-test.cpp: dil::platform's picker hooks (dil_pick.cpp)
    and the FileDialog control's native half (dil_file_dialog.cpp), against
    fake hooks. MSVC, desktop; no DIL runtime. The platform halves are checked
    on a phone with samples/pickprobe.

.EXAMPLE
    .\tests\controls-pick\pick-test.ps1
#>
$ErrorActionPreference = 'Stop'
$here = $PSScriptRoot
$root = (Resolve-Path (Join-Path $here '..\..')).Path
$work = Join-Path $root 'build\dil-pick-test'
New-Item -ItemType Directory -Force $work | Out-Null

$vs     = & "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -property installationPath
$vcvars = Join-Path $vs 'VC\Auxiliary\Build\vcvars64.bat'
$srcs   = @("$here\pick-test.cpp", "$root\dil\runtime\dil_pick.cpp", "$root\dil\runtime\dil_file_dialog.cpp") |
          ForEach-Object { "`"$_`"" }
$exe    = Join-Path $work 'pick-test.exe'
$bat = @('@echo off', "call `"$vcvars`" >nul 2>&1",
         "cl /nologo /std:c++17 /EHsc /O2 /W4 /utf-8 /I`"$root`" /Fo`"$work\\`" $($srcs -join ' ') /Fe`"$exe`"")
Set-Content -Path (Join-Path $work 'build.bat') -Value $bat -Encoding ASCII
$out = cmd /c (Join-Path $work 'build.bat') 2>&1
if ($LASTEXITCODE) { $out | Where-Object { "$_" -match 'error|warning' } | Select-Object -First 30; throw 'pick-test did not build' }
$out | Where-Object { "$_" -match 'warning' } | Select-Object -First 20
& $exe
exit $LASTEXITCODE
