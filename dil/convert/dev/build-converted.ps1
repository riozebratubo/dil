<#
.SYNOPSIS
    Configures and builds a qt2dil output project -- the libmain.so (arm64) and/or the desktop preview -- without
    making an APK and without touching out\.

.DESCRIPTION
    The same configure build.ps1 does (Ninja, the NDK toolchain), into build\<abi>-<leaf of the project>\, and then
    the requested CMake targets:
        main     the app's native library: dilc's output and the converted C++ compiled for arm64 (the strong check)
        preview  the desktop preview harness (host compiler)
    qt2dil's projects are named <app>-auto, so the build directories never meet the hand ports' (converted\<app>).

.EXAMPLE
    .\dil\convert\dev\build-converted.ps1 -Project an app's files
    .\dil\convert\dev\build-converted.ps1 -Project an app's files -Target preview
    .\dil\convert\dev\build-converted.ps1 -Project an app's files -Target main,preview -Clean
#>
[CmdletBinding()]
param(
    [Parameter(Mandatory = $true)] [string] $Project,
    [string[]] $Target = @('main'),
    [string]   $Abi = 'arm64-v8a',
    [int]      $MinSdk = 24,
    [switch]   $Clean,

    # Only configure (the CMake project must read): no target is built.
    [switch]   $ConfigureOnly,

    # Build on past a failing file (ninja -k 0) and count what failed: the C++ baseline metric.
    [switch]   $KeepGoing
)

$ErrorActionPreference = 'Stop'
$root = Split-Path (Split-Path (Split-Path $PSScriptRoot -Parent) -Parent) -Parent

$sdk = $env:ANDROID_SDK_ROOT
if (-not $sdk) { $sdk = $env:ANDROID_HOME }
if (-not $sdk) { $sdk = Join-Path $env:LOCALAPPDATA 'Android\Sdk' }
function Get-Newest([string] $dir) {
    Get-ChildItem $dir -Directory |
        Sort-Object { [version]($_.Name -replace '[^0-9.].*$', '') } |
        Select-Object -Last 1 -ExpandProperty FullName
}
$ndk      = Get-Newest (Join-Path $sdk 'ndk')
$cmakeBin = Join-Path (Get-Newest (Join-Path $sdk 'cmake')) 'bin'
$cmake    = Join-Path $cmakeBin 'cmake.exe'
$ninja    = Join-Path $cmakeBin 'ninja.exe'

$projectDir = (Resolve-Path -LiteralPath $Project).Path
$app        = Split-Path $projectDir -Leaf
$build      = Join-Path $root "build\$Abi-$app"
if ($Clean -and (Test-Path $build)) { Remove-Item $build -Recurse -Force }

# a JDK, for the input method bridge: as build.ps1 finds it; without one the app still builds
$javac = $null
$cands = @()
if ($env:JAVA_HOME) { $cands += Join-Path $env:JAVA_HOME 'bin\javac.exe' }
$cands += (Join-Path $env:LOCALAPPDATA 'Programs\Android Studio\jbr\bin\javac.exe'), 'C:\Program Files\Android\Android Studio\jbr\bin\javac.exe'
foreach ($c in $cands) { if ($c -and (Test-Path $c)) { $javac = $c; break } }
$imeArgs = @()
if ($javac) {
    $bt  = Get-Newest (Join-Path $sdk 'build-tools')
    $pl  = Get-ChildItem (Join-Path $sdk 'platforms') -Directory | Sort-Object { [double]($_.Name -replace 'android-', '') } | Select-Object -Last 1 -ExpandProperty FullName
    $imeArgs = @("-DDIL_JAVAC=$javac", "-DDIL_D8=$(Join-Path $bt 'd8.bat')", "-DDIL_ANDROID_JAR=$(Join-Path $pl 'android.jar')")
}

& $cmake -S $projectDir -B $build -G Ninja "-DCMAKE_MAKE_PROGRAM=$ninja" `
    "-DCMAKE_TOOLCHAIN_FILE=$ndk/build/cmake/android.toolchain.cmake" "-DANDROID_ABI=$Abi" "-DANDROID_PLATFORM=android-$MinSdk" `
    "-DANDROID_STL=c++_static" "-DDIL_APP_VARIANT=" "-DCMAKE_BUILD_TYPE=MinSizeRel" @imeArgs
if ($LASTEXITCODE) { throw 'cmake configure failed' }

if ($ConfigureOnly) { Write-Host "configured  $build"; return }

foreach ($t in $Target) {
    Write-Host "== building target $t in $build"
    $extra = if ($KeepGoing) { @('--', '-k', '0') } else { @() }
    $all = & $cmake --build $build --target $t @extra 2>&1 | ForEach-Object { "$_" }
    $code = $LASTEXITCODE
    $all | Set-Content (Join-Path $build "qt2dil-build-$t.log") -Encoding utf8
    $errors = @($all | Where-Object { $_ -match ' error: | error C\d+|fatal error' })
    $failed = @($all | Where-Object { $_ -match '^FAILED:' })
    $all | Where-Object { $_ -match 'error|Error|FAILED|\.dil[:(]\d|dilc:|warning: .*qt2dil|undefined' } | Select-Object -First 40
    Write-Host ("target {0}: {1} failed file(s), {2} error line(s)" -f $t, $failed.Count, $errors.Count)
    if ($code) { Write-Host "target $t FAILED (exit $code)"; exit 1 }
    Write-Host "target $t ok"
}
