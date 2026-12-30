<#
.SYNOPSIS
    Builds samples\thermostat for a Linux board with no window system (DRM/KMS or
    /dev/fb0, evdev): one static executable.

.DESCRIPTION
    Needs a GNU cross-compiler for the board. By default the aarch64 one under
    build\toolchains (-Fetch puts Arm's there, about 310 MB); -Gcc names another
    and -Triple its prefix (arm-none-linux-gnueabihf for a 32-bit board).

    What comes out is build\thermostat-linuxfb\thermostat, and a stripped copy
    beside it, which is the file to put on the board. Run it there from a
    console with nothing else holding the screen; DIL_FB=1 uses /dev/fb0 in place
    of KMS, DIL_DPI says what a dp is (dil\embedded\dil_board_linuxfb.cpp).

    Nothing here runs it: that is for a board.

.EXAMPLE
    .\tools\embedded\thermostat-linuxfb.ps1 -Fetch
    .\tools\embedded\thermostat-linuxfb.ps1 -Gcc D:\gcc-arm -Triple arm-none-linux-gnueabihf
#>
param(
    [switch] $Fetch,
    [string] $Gcc,
    [string] $Triple = 'aarch64-none-linux-gnu'
)
$ErrorActionPreference = 'Stop'

$root  = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$tools = Join-Path $root 'build\toolchains'
New-Item -ItemType Directory -Force -Path $tools | Out-Null

if ($Fetch -and -not (Get-ChildItem $tools -Directory -Filter "arm-gnu-toolchain-*$Triple" -ErrorAction SilentlyContinue)) {
    'fetching the compiler (about 310 MB)'
    $zip = Join-Path $tools 'linux-gcc.zip'
    & curl.exe -sL --fail -o $zip "https://developer.arm.com/-/media/Files/downloads/gnu/13.3.rel1/binrel/arm-gnu-toolchain-13.3.rel1-mingw-w64-i686-$Triple.zip"
    if ($LASTEXITCODE -ne 0) { throw 'thermostat-linuxfb.ps1: the compiler could not be fetched' }
    Expand-Archive -Path $zip -DestinationPath $tools -Force
    Remove-Item $zip
}
if (-not $Gcc) { $Gcc = (Get-ChildItem $tools -Directory -Filter "arm-gnu-toolchain-*$Triple" -ErrorAction SilentlyContinue | Select-Object -First 1).FullName }
if (-not $Gcc -or -not (Test-Path (Join-Path $Gcc "bin\$Triple-g++.exe"))) { throw "thermostat-linuxfb.ps1: no $Triple GCC (-Fetch gets Arm's, or -Gcc <folder>)" }

$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs      = & $vswhere -latest -products * -property installationPath
$cmake   = Join-Path $vs 'Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe'
$ninja   = Join-Path $vs 'Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja\ninja.exe'
$work    = Join-Path $root 'build\thermostat-linuxfb'

$ErrorActionPreference = 'Continue'
$cfg = & $cmake -S (Join-Path $root 'samples\thermostat') -B $work -G Ninja "-DCMAKE_MAKE_PROGRAM=$ninja" `
    "-DCMAKE_TOOLCHAIN_FILE=$((Join-Path $root 'dil\cmake\embedded-linux-gcc.cmake') -replace '\\', '/')" `
    "-DDIL_EMBEDDED_GCC=$($Gcc -replace '\\', '/')" "-DDIL_EMBEDDED_TRIPLE=$Triple" `
    "-DTHERMOSTAT_GLYPHS=$((Join-Path $root 'build\thermostat-glyphs.bin') -replace '\\', '/')" -DDIL_SOFT=ON -DDIL_BOARD=linuxfb -DDIL_PREBUILT_DILC=ON -DCMAKE_BUILD_TYPE=MinSizeRel 2>&1
if ($LASTEXITCODE -ne 0) { $cfg | Select-Object -Last 30 | ForEach-Object { "$_" }; throw 'thermostat-linuxfb.ps1: the configure failed' }
$out = & $ninja -C $work thermostat 2>&1
if ($LASTEXITCODE -ne 0) {
    $out | Where-Object { "$_" -match 'error|FAILED|undefined reference' } | Select-Object -First 40 | ForEach-Object { "$_" }
    throw 'thermostat-linuxfb.ps1: the build failed'
}
$exe = Join-Path $work 'thermostat'
& (Join-Path $Gcc "bin\$Triple-strip.exe") -o "$exe.stripped" $exe
"built: $exe"
"  for the board: $exe.stripped, {0:N0} bytes, linked statically" -f (Get-Item "$exe.stripped").Length
