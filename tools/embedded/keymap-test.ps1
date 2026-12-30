<#
.SYNOPSIS
    Checks what the keyboard layouts of dil/embedded/dil_keymap.h type.

.DESCRIPTION
    Compiles tools\embedded\keymap_test.cpp with Visual Studio's clang and runs
    it: the eight built-in layouts, dead keys, Caps Lock, AltGr and a layout
    from a file, with no keyboard and no Linux.

    The tables themselves are written by tools\embedded\gen_keymap.py.
#>
$ErrorActionPreference = 'Stop'
$root    = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs      = & $vswhere -latest -products * -property installationPath
$clang   = Join-Path $vs 'VC\Tools\Llvm\x64\bin\clang++.exe'
if (-not (Test-Path $clang)) { throw "keymap-test.ps1: no clang++ at $clang (Visual Studio's 'C++ Clang tools')" }
$work = Join-Path $root 'build\keymap-test'
New-Item -ItemType Directory -Force $work | Out-Null
Push-Location $root
try {
    & $clang -std=c++17 -Wall -Wextra -D_CRT_SECURE_NO_WARNINGS -I . tools\embedded\keymap_test.cpp -o (Join-Path $work 'keymap_test.exe')
    if ($LASTEXITCODE -ne 0) { throw 'keymap-test.ps1: it did not compile' }
} finally { Pop-Location }
Push-Location $work
try { & (Join-Path $work 'keymap_test.exe'); exit $LASTEXITCODE } finally { Pop-Location }
