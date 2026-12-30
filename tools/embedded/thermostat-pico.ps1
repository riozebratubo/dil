<#
.SYNOPSIS
    Builds samples\thermostat as firmware for an RP2350 (a Pico 2) with an ST7789
    panel on SPI: DIL with no operating system under it.

.DESCRIPTION
    Needs an arm-none-eabi GCC and the Pico SDK. By default they are looked for
    under build\toolchains (an xpack-arm-none-eabi-gcc-* folder and pico-sdk),
    where -Fetch puts them; -Gcc and -Sdk, or PICO_TOOLCHAIN_PATH and
    PICO_SDK_PATH, name others.

    What comes out is build\thermostat-pico\thermostat.elf and thermostat.bin, and
    the sizes: what the firmware takes of the flash and of the RAM before it
    starts. With -Uf2 the SDK's picotool is built too (it needs a host C++
    compiler on the PATH) and thermostat.uf2 is made, the file a Pico takes over
    USB.

    The wiring and the panel are dil\embedded\dil_board_pico.cpp's defaults; pass
    others as -Define DIL_PICO_PIN_CS=5, ...

    Nothing here runs the firmware: that is for a board.

.EXAMPLE
    .\tools\embedded\thermostat-pico.ps1 -Fetch
    .\tools\embedded\thermostat-pico.ps1
    .\tools\embedded\thermostat-pico.ps1 -Board pico2_w -Define DIL_PICO_WIDTH=240,DIL_PICO_HEIGHT=240
#>
param(
    [switch] $Fetch,
    [switch] $Uf2,
    [string] $Gcc,
    [string] $Sdk,
    [string] $Board = 'pico2',
    [switch] $FontBaked,
    [string[]] $Define = @()
)
$ErrorActionPreference = 'Stop'

$root  = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$tools = Join-Path $root 'build\toolchains'
New-Item -ItemType Directory -Force -Path $tools | Out-Null

if ($Fetch) {
    if (-not (Get-ChildItem $tools -Directory -Filter 'xpack-arm-none-eabi-gcc-*' -ErrorAction SilentlyContinue)) {
        'fetching the compiler (about 270 MB)'
        $zip = Join-Path $tools 'armgcc.zip'
        & curl.exe -sL --fail -o $zip 'https://github.com/xpack-dev-tools/arm-none-eabi-gcc-xpack/releases/download/v13.3.1-1.1/xpack-arm-none-eabi-gcc-13.3.1-1.1-win32-x64.zip'
        if ($LASTEXITCODE -ne 0) { throw 'thermostat-pico.ps1: the compiler could not be fetched' }
        Expand-Archive -Path $zip -DestinationPath $tools -Force
        Remove-Item $zip
    }
    if (-not (Test-Path (Join-Path $tools 'pico-sdk'))) {
        'fetching the Pico SDK'
        & git clone -q --depth 1 --branch 2.1.1 https://github.com/raspberrypi/pico-sdk.git (Join-Path $tools 'pico-sdk')
        if ($LASTEXITCODE -ne 0) { throw 'thermostat-pico.ps1: the Pico SDK could not be fetched' }
    }
}

if (-not $Gcc) { $Gcc = $env:PICO_TOOLCHAIN_PATH }
if (-not $Gcc) { $Gcc = (Get-ChildItem $tools -Directory -Filter 'xpack-arm-none-eabi-gcc-*' -ErrorAction SilentlyContinue | Select-Object -First 1).FullName }
if (-not $Sdk) { $Sdk = $env:PICO_SDK_PATH }
if (-not $Sdk) { $Sdk = Join-Path $tools 'pico-sdk' }
if (-not $Gcc -or -not (Test-Path (Join-Path $Gcc 'bin\arm-none-eabi-g++.exe'))) { throw 'thermostat-pico.ps1: no arm-none-eabi GCC (-Fetch gets one, or -Gcc <folder>)' }
if (-not (Test-Path (Join-Path $Sdk 'pico_sdk_init.cmake'))) { throw 'thermostat-pico.ps1: no Pico SDK (-Fetch gets it, or -Sdk <folder>)' }

$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs      = & $vswhere -latest -products * -property installationPath
$cmake   = Join-Path $vs 'Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe'
$ninja   = Join-Path $vs 'Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja\ninja.exe'
$work    = Join-Path $root 'build\thermostat-pico'

$env:PICO_SDK_PATH = $Sdk -replace '\\', '/'
$defines = $Define -join ';'
$ErrorActionPreference = 'Continue'
$cfg = & $cmake -S (Join-Path $root 'samples\thermostat') -B $work -G Ninja "-DCMAKE_MAKE_PROGRAM=$ninja" `
    "-DPICO_BOARD=$Board" -DPICO_PLATFORM=rp2350-arm-s "-DPICO_TOOLCHAIN_PATH=$($Gcc -replace '\\', '/')" `
    "-DTHERMOSTAT_FONT_BAKED=$(if ($FontBaked) { 'ON' } else { 'OFF' })" "-DTHERMOSTAT_BAKE_IMAGES=$(if ($FontBaked) { 'ON' } else { 'OFF' })" "-DTHERMOSTAT_GLYPHS=$((Join-Path $root 'build\thermostat-glyphs.bin') -replace '\\', '/')" -DDIL_SOFT=ON -DDIL_BOARD=pico -DDIL_PREBUILT_DILC=ON -DCMAKE_BUILD_TYPE=MinSizeRel `
    "-DPICO_NO_PICOTOOL=$(if ($Uf2) { 0 } else { 1 })" "-DDIL_BOARD_DEFINES=$defines" 2>&1
if ($LASTEXITCODE -ne 0) { $cfg | Select-Object -Last 30 | ForEach-Object { "$_" }; throw 'thermostat-pico.ps1: the configure failed' }
$out = & $ninja -C $work thermostat 2>&1
if ($LASTEXITCODE -ne 0) {
    $out | Where-Object { "$_" -match 'error|FAILED|undefined reference|will not fit' } | Select-Object -First 40 | ForEach-Object { "$_" }
    throw 'thermostat-pico.ps1: the build failed'
}

$elf = Join-Path $work 'thermostat.elf'
& (Join-Path $Gcc 'bin\arm-none-eabi-objcopy.exe') -O binary $elf (Join-Path $work 'thermostat.bin')
# the file a Pico held in BOOTSEL takes as a drive (picotool's job, done without it)
if (-not $Uf2) {
    python (Join-Path $PSScriptRoot 'bin2uf2.py') (Join-Path $work 'thermostat.bin') (Join-Path $work 'thermostat.uf2')
}
$size = (& (Join-Path $Gcc 'bin\arm-none-eabi-size.exe') $elf)[1] -split '\s+' | Where-Object { $_ }
"firmware: $elf"
"  flash  {0,9:N0} bytes (code, constants and the fonts; a Pico 2 has 4,194,304)" -f ([int]$size[0] + [int]$size[1])
"  RAM    {0,9:N0} bytes before it starts (a Pico 2 has 532,480; the rest is the heap and the stack)" -f ([int]$size[1] + [int]$size[2])
