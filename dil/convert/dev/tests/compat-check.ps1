# Compile-only check of dil/convert/qt2dil_compat.h with MSVC (the header is what every converted project includes).
$root = Split-Path (Split-Path (Split-Path (Split-Path $PSScriptRoot -Parent) -Parent) -Parent) -Parent
$tmp  = Join-Path $root 'build\qt2dil\compat-check'
New-Item -ItemType Directory -Force $tmp | Out-Null
# the placeholder the generator fills in
(Get-Content (Join-Path $root 'dil\convert\qt2dil_compat.h') -Raw).Replace('@DIL_COMPAT_LOG_TAG@', 'compat') | Set-Content (Join-Path $tmp 'dil_compat.h') -Encoding utf8
# the newest Visual Studio installed (18, 2022, ...; any edition)
$vcvars = Get-ChildItem "$env:ProgramFiles\Microsoft Visual Studio\*\*\VC\Auxiliary\Build\vcvars64.bat" -ErrorAction SilentlyContinue |
    Sort-Object { $v = 0; [void][int]::TryParse($_.FullName.Split('\')[3], [ref]$v)
                  @{ 2017 = 15; 2019 = 16; 2022 = 17 }[$v] ?? $v } -Descending |
    Select-Object -First 1 -ExpandProperty FullName
if (-not $vcvars) { Write-Host 'compat header: no Visual Studio (vcvars64.bat) found'; exit 1 }
$bat = Join-Path $tmp 'check.bat'
"@echo off`r`ncall `"$vcvars`" >nul 2>&1`r`ncl /nologo /std:c++17 /EHsc /W4 /permissive- /utf-8 /c /I`"$tmp`" /I`"$root`" `"$root\dil\convert\dev\tests\compat_test.cpp`" /Fo`"$tmp\compat_test.obj`"" | Set-Content $bat -Encoding ascii
& cmd /c $bat
if ($LASTEXITCODE) { Write-Host 'compat header: COMPILE FAILED'; exit 1 }
Write-Host 'compat header: compiles'
