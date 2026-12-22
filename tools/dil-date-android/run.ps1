<#
.SYNOPSIS
    Builds DIL's dates for Android with the NDK's clang++ (arm64-v8a and armeabi-v7a) and
    runs them on a phone: tests\runtime-date\date-modern-test.cpp on tzdata-mini and on
    the phone's own zones, and epoch_probe.cpp beside this script (the machine zone's
    round trips, 1650..3500 and every second across 1970).

    Made 2026-12-05, when rdil's tests found bionic's 32-bit localtime64_r/mktime64 wrong
    around 1970 and DIL was given the same fix (date_detail::machine_named_zone).

.EXAMPLE
    .\tools\dil-date-android\run.ps1
#>
param(
    [string[]] $Abis = @('arm64-v8a', 'armeabi-v7a'),
    [string] $Serial = $env:ANDROID_SERIAL
)
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$work = Join-Path $root 'build\dil-date-android'
New-Item -ItemType Directory -Force -Path $work | Out-Null

$sdk = $env:ANDROID_SDK_ROOT
if (-not $sdk) { $sdk = $env:ANDROID_HOME }
if (-not $sdk) { $sdk = Join-Path $env:LOCALAPPDATA 'Android\Sdk' }
$ndk = Get-ChildItem (Join-Path $sdk 'ndk') -Directory | Sort-Object { [version]($_.Name) } | Select-Object -Last 1
$clang = Join-Path $ndk.FullName 'toolchains\llvm\prebuilt\windows-x86_64\bin\clang++.exe'
$triple = @{ 'arm64-v8a' = 'aarch64-linux-android24'; 'armeabi-v7a' = 'armv7a-linux-androideabi24' }

$rt = Join-Path $root 'dil\runtime'
$runtime = @("$rt\dil_date.cpp", "$rt\dil_date_zone.cpp", "$rt\dil_date_parse.cpp", "$rt\dil_date_relative.cpp",
             "$rt\dil_i18n.cpp", "$rt\dil_screen.cpp", "$rt\dil_unicode.cpp",
             "$rt\locale\dil_loc_ru.cpp", "$rt\locale\dil_loc_ar.cpp", "$rt\locale\dil_loc_ar_EG.cpp",
             "$rt\locale\dil_loc_pl.cpp", "$rt\locale\dil_loc_ja.cpp")
$programs = @{
    'date-modern-test' = (Join-Path $root 'tests\runtime-date\date-modern-test.cpp')
    'epoch_probe'      = (Join-Path $PSScriptRoot 'epoch_probe.cpp')
}

$remote = '/data/local/tmp/dil-date'
& adb -s $Serial shell "rm -rf $remote; mkdir -p $remote" | Out-Null
& adb -s $Serial push (Join-Path $root 'tests\runtime-date\oracle.txt') "$remote/oracle.txt" | Out-Null
& adb -s $Serial push (Join-Path $root 'tests\runtime-date\tzdata-mini') "$remote/tzdata-mini" | Out-Null

$failed = 0
foreach ($abi in $Abis) {
    foreach ($p in $programs.Keys) {
        $exe = Join-Path $work "$p-$abi"
        $args_ = @("--target=$($triple[$abi])", '-std=c++17', '-O2', '-fPIE', '-pie', '-static-libstdc++', "-I$root",
                   $programs[$p]) + $runtime + @('-o', $exe)
        $out = & $clang @args_ 2>&1
        if ($LASTEXITCODE -ne 0) { $out | ForEach-Object { "$_" }; throw "build failed: $p $abi" }
        & adb -s $Serial push $exe "$remote/$p-$abi" | Out-Null
        & adb -s $Serial shell "chmod 755 $remote/$p-$abi" | Out-Null
    }
    $runs = @(
        @{ Name = 'date-modern-test (tzdata-mini)'; Cmd = "./date-modern-test-$abi oracle.txt tzdata-mini" },
        @{ Name = 'date-modern-test (system)';      Cmd = "./date-modern-test-$abi oracle.txt system" },
        @{ Name = 'epoch_probe';                    Cmd = "./epoch_probe-$abi" }
    )
    foreach ($r in $runs) {
        "==== $abi $($r.Name)"
        $out = & adb -s $Serial shell "cd $remote && $($r.Cmd) 2>&1; echo EXIT=`$?"
        $out | ForEach-Object { "$_" }
        if (-not ("$($out | Select-Object -Last 1)" -match '^EXIT=0')) { $failed++ }
    }
}
& adb -s $Serial shell "rm -rf $remote" | Out-Null
"$failed run(s) failed"
exit $failed
