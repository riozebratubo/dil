<#
.SYNOPSIS
    Builds qt2dil with MSVC's AddressSanitizer into build\qt2dil-asan\ (for chasing a crash or a heap error).

.EXAMPLE
    .\dil\convert\dev\build-qt2dil-asan.ps1
    $env:ASAN_OPTIONS = 'halt_on_error=1'
    .\build\qt2dil-asan\bin\qt2dil.exe an app's files autoconv\_t
#>
[CmdletBinding()]
param([switch] $Clean)

$ErrorActionPreference = 'Stop'
$root  = Split-Path (Split-Path (Split-Path $PSScriptRoot -Parent) -Parent) -Parent
$build = Join-Path $root 'build\qt2dil-asan'
$cmake = $null
$cache = Join-Path $root 'build\dilc\build\CMakeCache.txt'
if (Test-Path $cache) {
    $line = Select-String -Path $cache -Pattern '^CMAKE_COMMAND:INTERNAL=(.*)$' | Select-Object -First 1
    if ($line) { $cmake = $line.Matches[0].Groups[1].Value }
}
if (-not $cmake -or -not (Test-Path $cmake)) { $cmake = (Get-Command cmake -ErrorAction Stop).Source }
# ...and its generator (the Visual Studio this machine has), else cmake's default.
$generator = @()
if (Test-Path $cache) {
    $line = Select-String -Path $cache -Pattern '^CMAKE_GENERATOR:INTERNAL=(.*)$' | Select-Object -First 1
    if ($line) { $generator = @('-G', $line.Matches[0].Groups[1].Value) }
}
if ($Clean -and (Test-Path $build)) { Remove-Item -Recurse -Force $build }

& $cmake -S (Join-Path $root 'dil\compiler') -B $build @generator -A x64 `
    -DDILC_BUILD_CONVERTER=ON "-DQT2DIL_OUTPUT_DIR=$build\bin" `
    '-DCMAKE_CXX_FLAGS=/fsanitize=address /Zi /bigobj' '-DCMAKE_C_FLAGS=/fsanitize=address /Zi' `
    '-DCMAKE_EXE_LINKER_FLAGS=/INCREMENTAL:NO /DEBUG' | Out-Null
if ($LASTEXITCODE) { throw 'cmake configure failed' }
& $cmake --build $build --config Release --target qt2dil -- /m /v:minimal /nologo
if ($LASTEXITCODE) { throw 'qt2dil (asan) build failed' }
Write-Host "qt2dil      $build\bin\qt2dil.exe"

