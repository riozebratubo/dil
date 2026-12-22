<#
.SYNOPSIS
    DIL v11's device checks on the test phone: the back-key chain,
    and the lifecycle counters. Screenshots go to build\v11s3\.

.DESCRIPTION
    Assumes the app is installed (build.ps1 -Install -Serial <serial>), and
    that the DIL screen's persisted `page` is 13 -- the "v11 platform" tab --
    or that -OpenTab is given. Coordinates are for the 1080x2400 Xiaomi at
    DIL scale 2.75 (see the dil-test-devices memory); taps are zero-length
    swipes, since `input tap` lands the press and release in one frame.

    Back chain, after pushing the page's StackView and opening its popup:
        1 closes the popup, 2 pops the stack, 3 is the screen's onBackPressed
        (back to the first tab), 4 leaves the app.

.EXAMPLE
    .\tests\runtime-platform\device-stage3.ps1 -OpenTab
#>
[CmdletBinding()]
param(
    [string] $Serial = $env:ANDROID_SERIAL,
    [switch] $OpenTab
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$out  = Join-Path $root 'build\v11s3'
New-Item -ItemType Directory -Force -Path $out | Out-Null

function Dev { & adb.exe -s $Serial @args }
function Tap([int] $x, [int] $y) { Dev shell input swipe $x $y $x $y 150 | Out-Null; Start-Sleep -Milliseconds 1500 }
function Shot([string] $name) { $p = Join-Path $out "$name.png"; cmd /c "adb -s $Serial exec-out screencap -p > `"$p`""; $p }
function Top { (Dev shell dumpsys activity activities | Select-String 'topResumedActivity').ToString().Trim() }

Dev shell input keyevent KEYCODE_WAKEUP | Out-Null
Dev shell am force-stop com.example.dilmin | Out-Null
Dev shell am start -n com.example.dilmin/android.app.NativeActivity | Out-Null
Start-Sleep 5
Tap 504 274                      # "Open DIL screen", in the ImGui gallery
if ($OpenTab) { Tap 438 808 }    # the "v11 platform" tab
Dev shell input swipe 540 2000 540 900 600 | Out-Null   # down to the Back section
Start-Sleep 2

Tap 540 1896                     # "Push a page"
Tap 254 1752                     # "Open a popup"
Shot 'chain0' | Out-Null
foreach ($i in 1..4) {
    Dev shell input keyevent KEYCODE_BACK | Out-Null
    Start-Sleep 2
    Shot "chain$i" | Out-Null
    "after Back $i : $(Top)"
}
"(expected: 1 popup closed, 2 stack popped, 3 first tab, 4 left the app)"
"screenshots: $out\chain0..4.png"
