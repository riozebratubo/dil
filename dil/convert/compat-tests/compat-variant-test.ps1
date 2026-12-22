<#
.SYNOPSIS
    Builds and runs compat-variant-test.cpp, compat-signal-test.cpp, compat-sql-test.cpp and
    cmake-eval-test.cpp (qt2dil's CMake reader against CMake's rules): what
    dil/convert's qt2dil_compat.h and qt2dil_compat_sql.h (the headers every
    converted project includes) do at run time, against Qt 6.12 -- Variant's
    and arg()'s conversions, and SqlQuery's bind / exec rounds -- on the
    desktop (MSVC). dil\convert\dev\tests\compat-check.ps1 only compiles them.

.EXAMPLE
    .\dil\convert\compat-tests\compat-variant-test.ps1
#>
[CmdletBinding()]
param([switch] $Quiet)   # tests\dil-test.ps1 passes it

$ErrorActionPreference = 'Stop'
$here = $PSScriptRoot
$root = (Resolve-Path (Join-Path $here '..\..\..')).Path
$work = Join-Path $root 'build\convert-compat-test'
New-Item -ItemType Directory -Force $work | Out-Null
# The placeholder the generator fills in, as dil\convert\dev\tests\compat-check.ps1 does.
(Get-Content (Join-Path $root 'dil\convert\qt2dil_compat.h') -Raw).Replace('@DIL_COMPAT_LOG_TAG@', 'compat') |
    Set-Content (Join-Path $work 'dil_compat.h') -Encoding utf8
Copy-Item (Join-Path $root 'dil\convert\qt2dil_compat_sql.h') (Join-Path $work 'dil_compat_sql.h') -Force

$vs     = & "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -property installationPath
$vcvars = Join-Path $vs 'VC\Auxiliary\Build\vcvars64.bat'
$sqlite = Join-Path $root 'dil\third_party\sqlite'
$flags  = "/nologo /std:c++17 /EHsc /O2 /W4 /utf-8 /DNOMINMAX /I`"$work`" /I`"$root`" /I`"$sqlite`" /Fo`"$work/`""
$lines  = @('@echo off', "call `"$vcvars`" >nul 2>&1")
# SQLite once: it takes a while, and it does not change.
if (-not (Test-Path (Join-Path $work 'sqlite3.obj'))) {
    $lines += "cl /nologo /c /O2 /W0 /Fo`"$work/`" `"$sqlite\sqlite3.c`" || exit /b 1"
}
$lines += "cl $flags `"$here\compat-variant-test.cpp`" `"$root\dil\runtime\dil_signal.cpp`" /Fe`"$work\compat-variant-test.exe`" || exit /b 1"
$lines += "cl $flags `"$here\compat-signal-test.cpp`" `"$root\dil\runtime\dil_signal.cpp`" /Fe`"$work\compat-signal-test.exe`" || exit /b 1"
$lines += "cl $flags `"$here\compat-sql-test.cpp`" `"$root\dil\runtime\dil_signal.cpp`" `"$root\dil\sql\dil_sql.cpp`" `"$work\sqlite3.obj`" /Fe`"$work\compat-sql-test.exe`" || exit /b 1"
$lines += "cl $flags `"$here\cmake-eval-test.cpp`" `"$root\dil\convert\qt2dil_cmake.cpp`" `"$root\dil\convert\qt2dil_util.cpp`" /Fe`"$work\cmake-eval-test.exe`" || exit /b 1"
Set-Content -Path (Join-Path $work 'build.bat') -Value $lines -Encoding ASCII
$out = cmd /c (Join-Path $work 'build.bat') 2>&1
if ($LASTEXITCODE) { $out | Where-Object { "$_" -match 'error|warning' } | Select-Object -First 30; throw 'the convert-compat tests did not build' }
$out | Where-Object { "$_" -match 'warning' } | Select-Object -First 20
$failed = 0
$cmakeScratch = Join-Path $work 'cmake-eval-scratch'
if (Test-Path $cmakeScratch) { Remove-Item -Recurse -Force $cmakeScratch }
& (Join-Path $work 'cmake-eval-test.exe') $cmakeScratch
if ($LASTEXITCODE) { $failed += 1 }
foreach ($exe in 'compat-variant-test.exe', 'compat-signal-test.exe', 'compat-sql-test.exe') {
    & (Join-Path $work $exe)
    if ($LASTEXITCODE) { $failed += 1 }
}
exit $failed
