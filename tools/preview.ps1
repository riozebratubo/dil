<#
.SYNOPSIS
    Builds the DIL desktop preview and runs it.

.DESCRIPTION
    The preview is a host build hanging off the app's build directory as the
    `preview` target (see dil_add_preview() in dil/CMakeLists.txt). It is not
    part of the app's build, so it has to be asked for; this does that, then
    launches dil-preview.exe.

    The first run also copies the font the device draws with into
    build\preview\, so text measures here exactly as it does on the phone. That
    needs a device attached once; without one the preview falls back to a
    Windows face and says so in its title bar. -NoFont skips the check.

    Anything this script does not recognise is passed to the preview, so its own
    options are written exactly as dil-preview takes them. Do not separate them
    with `--`: PowerShell reads a bare `--` itself and fails before this script
    runs.

.EXAMPLE
    .\tools\preview.ps1 -Project samples\demo
    .\tools\preview.ps1 -Project samples\demo --device 1 --zoom 0.4
    .\tools\preview.ps1 -Project samples\demo -NoBuild --zoom 0.5 --shot shot.bmp
    .\tools\preview.ps1 -Project samples\demo -NoBuild --list
    .\tools\preview.ps1 -Project samples\notes
    .\tools\preview.ps1 -Project samples\controlsgallery -Variant fluent
#>
[CmdletBinding(PositionalBinding = $false)]
param(
    [string] $Abi = 'arm64-v8a',

    # The app: its folder, relative to the current folder or full, as build.ps1 built
    # it. Nothing is looked up by name; there is no default.
    [string] $Project = '',
    # One of the app's variants (a DIL style, for samples\controlsgallery), as
    # build.ps1 -Variant built it: the preview is build\<abi>-<app>-<variant>'s.
    [string] $Variant = '',

    # Skip the build and run whatever was built last.
    [switch] $NoBuild,

    # Build it but do not run it.
    [switch] $BuildOnly,

    # Do not try to fetch the device's font.
    [switch] $NoFont,

    # Which device to pull the font from, when more than one is attached.
    [string] $Serial = $env:ANDROID_SERIAL,

    # The DIL checkout that builds and previews the app, when it is not this one: its own
    # tools\preview.ps1 takes over. Without it: DIL_ROOT, the app's dil-root.txt, else this checkout
    # (BUILD.md, "Which DIL builds an app").
    [string] $DilRoot = '',

    # Everything else goes to dil-preview.exe.
    [Parameter(ValueFromRemainingArguments = $true)]
    [string[]] $PreviewArgs = @()
)

$ErrorActionPreference = 'Stop'
$root  = Split-Path $PSScriptRoot -Parent
if (-not $Project) { throw 'name the app: -Project <folder>, relative to the current folder or full -- samples\demo' }
# Which DIL checkout (BUILD.md, "Which DIL builds an app"): another one's own preview.ps1 takes over.
. (Join-Path $PSScriptRoot 'dil-root.ps1')
$dilRootFound = Resolve-DilRoot $DilRoot $Project $root
if ($dilRootFound -ne (Get-DilFullPath $root)) { exit (Invoke-DilAt $dilRootFound 'tools\preview.ps1' $PSBoundParameters) }
$projectDir = (Resolve-Path -LiteralPath $Project -ErrorAction Stop).Path
# Its name as build.ps1 gives it: set(DIL_APP_NAME <name>) in its CMakeLists.txt, else the folder's.
$app = Split-Path $projectDir -Leaf
$cm  = Join-Path $projectDir 'CMakeLists.txt'
if (Test-Path -LiteralPath $cm) {
    $m = Select-String -LiteralPath $cm -Pattern '^\s*set\(\s*DIL_APP_NAME\s+"?([A-Za-z0-9_.-]+)"?\s*\)' | Select-Object -First 1
    if ($m) { $app = $m.Matches[0].Groups[1].Value }
}
if ($Variant) { $app = "$app-$Variant" }
$build = Join-Path $root "build\$Abi-$app"
$exe   = Join-Path $build 'dil-preview\bin\dil-preview.exe'

function Get-Sdk {
    $sdk = $env:ANDROID_SDK_ROOT
    if (-not $sdk) { $sdk = $env:ANDROID_HOME }
    if (-not $sdk) { $sdk = Join-Path $env:LOCALAPPDATA 'Android\Sdk' }
    return $sdk
}

# ---------------------------------------------------------------------------
# The device's font
# ---------------------------------------------------------------------------
#
# dil_add_preview() compiles this path in as the default, so having the file
# here is all it takes. Missing is not fatal: the preview says in its title bar
# that its metrics will not match the device.

if (-not $NoFont) {
    $font = Join-Path $root 'build\preview\Roboto-Regular.ttf'
    if (-not (Test-Path $font)) {
        $adb = Join-Path (Get-Sdk) 'platform-tools\adb.exe'
        $attached = @()
        if (Test-Path $adb) {
            $attached = @(& $adb devices | Select-Object -Skip 1 |
                          Where-Object { $_ -match '\sdevice\s*$' })
        }

        if ($attached.Count -eq 0) {
            Write-Host 'no device attached: the preview will fall back to a Windows font.' -ForegroundColor Yellow
            Write-Host 'Run .\tools\dil-v3\pull-font.ps1 once a phone is plugged in.'
        }
        elseif ($attached.Count -gt 1 -and -not $Serial) {
            Write-Host 'more than one device attached; not guessing which font to pull.' -ForegroundColor Yellow
            $attached | ForEach-Object { Write-Host "  $_" }
            Write-Host 'Pass -Serial <serial> to fetch it.'
        }
        else {
            Write-Host 'fetching the device font (once)...'
            try {
                & (Join-Path $PSScriptRoot 'dil-v3\pull-font.ps1') -Serial $Serial
            } catch {
                Write-Host "could not pull the font: $_" -ForegroundColor Yellow
                Write-Host 'The preview will fall back to a Windows font.'
            }
        }
        Write-Host ''
    }
}

# ---------------------------------------------------------------------------
# Build
# ---------------------------------------------------------------------------

if (-not $NoBuild) {
    if (-not (Test-Path (Join-Path $build 'CMakeCache.txt')) -or (Test-DilBuildMoved $build $projectDir)) {
        throw "$build is not configured yet for $projectDir. Run .\build.ps1 $Project$(if ($Variant) { " -Variant $Variant" }) first."
    }

    $cmakeDir = Get-ChildItem (Join-Path (Get-Sdk) 'cmake') -Directory |
        Sort-Object { [version]($_.Name -replace '[^0-9.].*$', '') } |
        Select-Object -Last 1 -ExpandProperty FullName
    $cmake = Join-Path $cmakeDir 'bin\cmake.exe'
    if (-not (Test-Path $cmake)) { throw "cmake not found: $cmake" }

    & $cmake --build $build --target preview
    if ($LASTEXITCODE) { throw 'preview build failed' }
}

if (-not (Test-Path $exe)) {
    if ($NoBuild) {
        throw "not built yet: $exe`nRun .\tools\preview.ps1 without -NoBuild first."
    }
    throw "the build reported success but produced nothing: $exe"
}

Write-Host ''
Write-Host ('{0}  ({1:N0} bytes)' -f $exe, (Get-Item $exe).Length)

if ($BuildOnly) { return }

# A stray `--` would reach the preview as an unknown option.
$forward = @($PreviewArgs | Where-Object { $_ -ne '--' })

& $exe @forward
exit $LASTEXITCODE
