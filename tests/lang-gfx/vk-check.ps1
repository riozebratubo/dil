<#
.SYNOPSIS
    compile-checks the Vulkan backend (and the files that include the
    SPIR-V built-ins) on Windows, where there is no Linux sysroot.

.DESCRIPTION
    Regenerates build\gfx-vkcheck\dil_spirv_builtins.h and dil_msl_builtins.h with
    the dilc in build\dilc\bin (so a built-in shader the translators refuse fails
    here), then runs the NDK's clang over each file with -fsyntax-only as a
    non-Android Linux target (-U__ANDROID__, DIL_HAVE_VULKAN, DIL_GPU_DISPATCH):
    the NDK sysroot has vulkan_core.h and dlfcn.h, which is all dil_vulkan.cpp
    needs to be type-checked. Nothing is linked or run.

.EXAMPLE
    .\tests\lang-gfx\vk-check.ps1
#>
[CmdletBinding()]
param(
    [string[]] $Files = @('dil\render\dil_vulkan.cpp', 'dil\render\dil_gradient.cpp')
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
Set-Location $root
$out = Join-Path $root 'build\gfx-vkcheck'
New-Item -ItemType Directory -Force -Path $out | Out-Null

$dilc = Join-Path $root 'build\dilc\bin\dilc.exe'
& $dilc --spirv-builtins (Join-Path $out 'dil_spirv_builtins.h')
if ($LASTEXITCODE) { throw 'dilc --spirv-builtins failed' }
& $dilc --msl-builtins (Join-Path $out 'dil_msl_builtins.h')
if ($LASTEXITCODE) { throw 'dilc --msl-builtins failed' }

$sdk = if ($env:ANDROID_SDK_ROOT) { $env:ANDROID_SDK_ROOT } elseif ($env:ANDROID_HOME) { $env:ANDROID_HOME } else { Join-Path $env:LOCALAPPDATA 'Android\Sdk' }
$ndk = Get-ChildItem (Join-Path $sdk 'ndk') -Directory | Sort-Object { [version]$_.Name } | Select-Object -Last 1
$clang = Join-Path $ndk.FullName 'toolchains\llvm\prebuilt\windows-x86_64\bin\clang++.exe'

$failed = 0
foreach ($f in $Files) {
    $diag = (& $clang --target=x86_64-linux-android26 -U__ANDROID__ -fsyntax-only -std=c++17 -Wall -Wextra `
                 "-I$root" "-I$out" -DDIL_HAVE_VULKAN -DDIL_GPU_DISPATCH $f 2>&1 | Out-String).Trim()
    if ($LASTEXITCODE -or $diag) {
        $failed++
        Write-Host "FAIL  $f" -ForegroundColor Red
        Write-Host $diag
    } else {
        Write-Host "ok    $f" -ForegroundColor Green
    }
}
exit $failed
