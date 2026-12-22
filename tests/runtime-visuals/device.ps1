<#
.SYNOPSIS
    Drives the app on a phone for v7's checks: open the DIL screen, pick a page,
    tap a point, take a screenshot, read a line back.

.DESCRIPTION
    The app starts on its ImGui gallery, so every run has to press "Open DIL
    screen" first and then the page's tab. Doing that by hand is how a tap ends
    up landing on the gallery and scrolling it instead, so it lives here.

    A tap is a zero-length swipe with a duration: `input tap` puts the press and
    the release in one frame and the app never sees a click (see the device note
    in the project memory).

.EXAMPLE
    .\tests\runtime-visuals\device.ps1 -Page 4 -Shot build\v7-page.png
    .\tests\runtime-visuals\device.ps1 -Page 4 -Tap 192,628 -Shot build\v7-tap.png -Line 580,50
#>
[CmdletBinding()]
param(
    [string] $Serial = $env:ANDROID_SERIAL,

    # Which tab to open, 0-4; -1 leaves whatever page is up.
    [int] $Page = -1,

    # Points to tap on the page, in device px, each as "x,y".
    [string[]] $Tap = @(),

    [string] $Shot,

    # Also save a crop "y,height" of the shot, for reading a status line.
    [string] $Line,

    # Skip pressing "Open DIL screen", when it is already up.
    [switch] $NoOpen
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
Set-Location $root

# Not called "Adb": PowerShell matches command names without case, so a
# function of that name would find itself inside its own body and recurse until
# it hangs. `adb.exe` for the same reason.
function Dev { & adb.exe -s $Serial @args }

function Press([int]$x, [int]$y) {
    Dev shell input swipe $x $y $x $y 130 | Out-Null
    Start-Sleep -Milliseconds 700
}

function Grab([string]$path) {
    # Redirected by the shell rather than captured into a variable: PowerShell
    # decodes a native command's output as text, which turns a PNG into
    # nonsense. `exec-out` so nothing translates the line endings either.
    $full = Join-Path $root $path
    & cmd.exe /c "adb.exe -s $Serial exec-out screencap -p > `"$full`""
}

# Awake first: the display is meant to stay on, but it dozes, and then every
# screenshot is solid black with nothing in logcat to say why. Sent every time
# rather than asked about -- `dumpsys power` prints a great deal and waking an
# awake phone does nothing.
Dev shell input keyevent KEYCODE_WAKEUP | Out-Null
Start-Sleep -Milliseconds 500

# Foreground, so no gesture can land in another app. The one-line form of the
# question: the full activity dump is several hundred kilobytes.
$top = Dev shell "dumpsys activity activities | grep topResumedActivity"
if ("$top" -notmatch 'com\.example\.dilmin') {
    Dev shell am start -n com.example.dilmin/android.app.NativeActivity | Out-Null
    Start-Sleep -Seconds 2
}

# "Open DIL screen" is the full-width button under the menu bar.
if (-not $NoOpen) { Press 500 274 }

# The tabs, as the Flow lays them out at 1080 px and scale 2.75: four across and
# the fifth wrapped onto a second row.
$tabs = @{ 0 = @(117, 367); 1 = @(333, 367); 2 = @(563, 367); 3 = @(755, 367); 4 = @(143, 511) }
if ($Page -ge 0) {
    if (-not $tabs.ContainsKey($Page)) { throw "no tab $Page" }
    Press $tabs[$Page][0] $tabs[$Page][1]
}

foreach ($t in $Tap) {
    $p = $t -split ','
    Press ([int]$p[0]) ([int]$p[1])
}

if ($Shot) {
    Grab $Shot
    "wrote $Shot"
    if ($Line) {
        $lp = $Line -split ','
        Add-Type -AssemblyName System.Drawing
        $b = [System.Drawing.Bitmap]::FromFile((Join-Path $root $Shot))
        $r = New-Object System.Drawing.Rectangle 0, ([int]$lp[0]), $b.Width, ([int]$lp[1])
        $c = $b.Clone($r, $b.PixelFormat)
        $out = [System.IO.Path]::ChangeExtension((Join-Path $root $Shot), $null) + 'line.png'
        $c.Save($out, [System.Drawing.Imaging.ImageFormat]::Png)
        $c.Dispose(); $b.Dispose()
        "wrote $out"
    }
}
