<#
.SYNOPSIS
    Cross-builds a dil_add_test() suite for the phone and runs it there
    (DIL Test's plain-executable device path).

.DESCRIPTION
    A dil_add_test() target with no DIL screens under test -- the core, json,
    sql, zip, xml, layout, the UI harness without grab() -- needs no APK: it
    is a plain executable, cross-built with the NDK's clang the same way
    build.ps1 builds an app, then pushed to /data/local/tmp and run with `adb
    shell`. No install, so the MIUI install troubles this project has hit
    elsewhere do not apply here. Anything that touches JNI (bt, the Android
    net backend, the IME bridge, FileProvider) or opens a GL surface (grab(),
    stage T4) needs the *other* device path instead: dil_android_test_apk(),
    packaged and installed with build.ps1 -Project <that test's directory>.

    This script only cross-builds and runs; it never touches your desktop
    build tree, and it is meant to be run by hand against a real phone --
    device testing is the user's own (see the project's own build-permission
    note), not something to wire into an automatic loop.

.EXAMPLE
    .\tests\dil-test-device.ps1 -Project dil\test\selftest -Target selftest_pass
    .\tests\dil-test-device.ps1 -Project dil\test\proof\t3 -Target t3_states -TestArgs -v2
    .\tests\dil-test-device.ps1 -Project ..\myapp\tests -Target tst_database -Serial <serial>
#>
[CmdletBinding()]
param(
    # A directory with its own CMakeLists.txt that calls dil_add_test().
    [Parameter(Mandatory)] [string] $Project,

    # One or more dil_add_test() target names in that CMakeLists.txt.
    [Parameter(Mandatory)] [string[]] $Target,

    [ValidateSet('arm64-v8a', 'armeabi-v7a', 'x86_64')]
    [string] $Abi = 'arm64-v8a',

    [int] $MinSdk = 24,

    # Passed on to every target's own command line (e.g. -v2, -shuffle,
    # -update-goldens); the same for all of them in one run.
    [string[]] $TestArgs = @(),

    [string] $Serial = $env:ANDROID_SERIAL,

    [switch] $Clean
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot

$sdk = $env:ANDROID_SDK_ROOT
if (-not $sdk) { $sdk = $env:ANDROID_HOME }
if (-not $sdk) { $sdk = Join-Path $env:LOCALAPPDATA 'Android\Sdk' }
if (-not (Test-Path $sdk)) { throw "Android SDK not found. Set ANDROID_SDK_ROOT." }

function Get-Newest([string] $dir) {
    Get-ChildItem $dir -Directory |
        Sort-Object { [version]($_.Name -replace '[^0-9.].*$', '') } |
        Select-Object -Last 1 -ExpandProperty FullName
}

$ndk      = Get-Newest (Join-Path $sdk 'ndk')
$cmakeBin = Join-Path (Get-Newest (Join-Path $sdk 'cmake')) 'bin'
$cmake    = Join-Path $cmakeBin 'cmake.exe'
$ninja    = Join-Path $cmakeBin 'ninja.exe'
$adb      = Join-Path $sdk 'platform-tools\adb.exe'
foreach ($t in @($cmake, $ninja, $adb)) {
    if (-not (Test-Path $t)) { throw "missing tool: $t" }
}

function Dev { & $adb @(if ($Serial) { @('-s', $Serial) } else { @() }) @args }

$projectDir = (Resolve-Path -LiteralPath $Project).Path
if (-not (Test-Path (Join-Path $projectDir 'CMakeLists.txt'))) {
    throw "$Project has no CMakeLists.txt"
}
$projectName = Split-Path $projectDir -Leaf
$build = Join-Path $root "build\$Abi-devtest-$projectName"

Write-Host "SDK   $sdk"
Write-Host "NDK   $(Split-Path $ndk -Leaf)"
Write-Host "abi   $Abi   minSdk $MinSdk"
Write-Host "build $build"
Write-Host ''

if ($Clean -and (Test-Path $build)) { Remove-Item $build -Recurse -Force }

& $cmake -S $projectDir -B $build -G Ninja `
    "-DCMAKE_MAKE_PROGRAM=$ninja" `
    "-DCMAKE_TOOLCHAIN_FILE=$ndk/build/cmake/android.toolchain.cmake" `
    "-DANDROID_ABI=$Abi" `
    "-DANDROID_PLATFORM=android-$MinSdk" `
    "-DANDROID_STL=c++_static" `
    "-DCMAKE_BUILD_TYPE=RelWithDebInfo"
if ($LASTEXITCODE) { throw 'cmake configure failed' }

& $cmake --build $build --target $Target
if ($LASTEXITCODE) { throw 'build failed' }

$devRoot = '/data/local/tmp/dil-test'
$overallFailed = 0
$results = @()

foreach ($t in $Target) {
    $exe = Join-Path $build $t
    if (-not (Test-Path $exe)) { throw "no executable at $exe -- check the target name" }

    $devDir = "$devRoot/$t"
    Dev shell "mkdir -p $devDir" | Out-Null
    Dev push $exe "$devDir/$t" | Out-Null
    Dev shell "chmod +x $devDir/$t" | Out-Null

    # golden/ and any other data directory the suite's own
    # CMakeLists.txt keeps beside itself, relative paths -- matches()'s and
    # ctest's WORKING_DIRECTORY convention on the desktop.
    $goldenDir = Join-Path $projectDir 'golden'
    if (Test-Path $goldenDir) {
        Dev push $goldenDir "$devDir/golden" | Out-Null
    }

    Write-Host ''
    Write-Host "=== $t (device) ===" -ForegroundColor Cyan
    $argLine = ($TestArgs -join ' ')
    $output = Dev shell "cd $devDir && ./$t $argLine 2>&1"
    $output | ForEach-Object { Write-Host $_ }

    $totals = $output | Select-String 'Totals: (\d+) passed, (\d+) failed' | Select-Object -Last 1
    if ($totals) {
        $failed = [int]$totals.Matches[0].Groups[2].Value
    } else {
        $failed = 1   # no Totals line at all: treat as a failure, not a silent pass
        Write-Host "warning: no 'Totals:' line seen for $t" -ForegroundColor Yellow
    }
    $overallFailed += $failed
    $results += [pscustomobject]@{ Target = $t; Failed = $failed }

    # -update-goldens (T4): pull back whatever golden/ now holds.
    if ($TestArgs -contains '-update-goldens' -and (Test-Path $goldenDir)) {
        Dev pull "$devDir/golden" $projectDir | Out-Null
    }
}

Write-Host ''
Write-Host '=== summary ===' -ForegroundColor Cyan
$results | Format-Table -AutoSize
exit ([Math]::Min($overallFailed, 127))
