<#
.SYNOPSIS
    What Zed's DIL tasks run: build, install, preview, screenshot and logcat for
    the app that owns the current file.

.DESCRIPTION
    The app is the nearest directory above the file whose CMakeLists.txt calls
    dil_app() (or the older dil_android_app()); its name is the directory's, as build.ps1 -Project names it.
    The repository (build.ps1, tools\preview.ps1) is the one this script lives in.

.EXAMPLE
    .\zed\tools\dil-task.ps1 preview samples\notes\notes.dil
#>
param(
    [Parameter(Mandatory)][ValidateSet('build', 'install', 'preview', 'shot', 'logcat', 'logcat-app', 'debugbuild')][string] $Verb,
    [Parameter(Mandatory)][string] $File
)
$ErrorActionPreference = 'Stop'
$root = Split-Path (Split-Path $PSScriptRoot -Parent) -Parent

$dir = Split-Path (Resolve-Path $File).Path -Parent
$app = $null
while ($dir) {
    $cm = Join-Path $dir 'CMakeLists.txt'
    if ((Test-Path $cm) -and ((Get-Content $cm -Raw) -match '(?m)^\s*dil_(android_)?app\s*\(')) { $app = $dir; break }
    $up = Split-Path $dir -Parent
    if (-not $up -or $up -eq $dir) { break }
    $dir = $up
}
if (-not $app) { throw "no dil_app() CMakeLists.txt above $File" }
$name = Split-Path $app -Leaf
Write-Host "app: $name  ($app)"

switch ($Verb) {
    'build'   { & (Join-Path $root 'build.ps1') -Project $app }
    'install' { & (Join-Path $root 'build.ps1') -Project $app -Install }
    'preview' {
        if (-not (Test-Path (Join-Path $root "build\arm64-v8a-$name\CMakeCache.txt"))) {
            Write-Host 'not configured yet: building once first...'
            & (Join-Path $root 'build.ps1') -Project $app
        }
        & (Join-Path $root 'tools\preview.ps1') -Project $app
    }
    'shot' {
        $out = Join-Path $root "out\$name-preview.bmp"
        & (Join-Path $root 'tools\preview.ps1') -Project $app --shot $out
        Write-Host "saved $out"
    }
    'debugbuild' {
        # The preview with a PDB and no optimisation (DIL_PREVIEW_DEBUG_INFO, dil/CMakeLists.txt).
        $env:DIL_PREVIEW_DEBUG_INFO = '1'
        & (Join-Path $root 'build.ps1') -Project $app
        & (Join-Path $root 'tools\preview.ps1') -Project $app -BuildOnly
        Write-Host ''
        Write-Host "debug preview built. Re-run zed\install.ps1 once (it lists it), then start 'DIL preview: $name' in Zed's debugger (F5)."
    }
    'logcat-app' {
        # Only this app's lines: logcat --pid of the app's process, followed across restarts.
        $sdk = if ($env:ANDROID_SDK_ROOT) { $env:ANDROID_SDK_ROOT } elseif ($env:ANDROID_HOME) { $env:ANDROID_HOME } else { Join-Path $env:LOCALAPPDATA 'Android\Sdk' }
        $adb = Join-Path $sdk 'platform-tools\adb.exe'
        $pkgs = @(Get-ChildItem $app -Filter 'AndroidManifest*.xml' | ForEach-Object {
            if ((Get-Content $_.FullName -Raw) -match 'package="([^"]+)"') { $Matches[1] } } | Select-Object -Unique)
        if (-not $pkgs) { throw "no package= in an AndroidManifest*.xml under $app" }
        Write-Host "package(s): $($pkgs -join ', ')  (Ctrl-C to stop)"
        $waiting = $false
        while ($true) {
            $pidNow = $null
            foreach ($pk in $pkgs) {
                $out = (& $adb shell pidof $pk 2>$null | Out-String).Trim()
                if ($out -match '^\d+') { $pidNow = ($out -split '\s+')[0]; break }
            }
            if (-not $pidNow) {
                if (-not $waiting) { Write-Host 'waiting for the app to start...'; $waiting = $true }
                Start-Sleep -Seconds 1
                continue
            }
            $waiting = $false
            Write-Host "--- pid $pidNow ---"
            & $adb logcat -v time --pid=$pidNow
            Write-Host '--- the app exited ---'
        }
    }
    'logcat' {
        $sdk = if ($env:ANDROID_SDK_ROOT) { $env:ANDROID_SDK_ROOT } elseif ($env:ANDROID_HOME) { $env:ANDROID_HOME } else { Join-Path $env:LOCALAPPDATA 'Android\Sdk' }
        & (Join-Path $sdk 'platform-tools\adb.exe') logcat -v time
    }
}
