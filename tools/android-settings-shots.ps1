<#
.SYNOPSIS
    Cold-start screenshots of installed DIL apps on the attached phone under
    the default settings, a larger system font scale and another density: the
    check that text comes out the same size after a change to how the host
    starts. Run it once per build (-Tag base, -Tag new), then compare.

.DESCRIPTION
    For each setting and package: stop, start (am start -W, which returns when
    the first frame is on the screen), one picture at once ("early") and one
    after -SettleSeconds ("settled"). The font scale and density are put back
    when it ends, whatever happened.

.EXAMPLE
    tools\android-settings-shots.ps1 -Tag new -Packages com.example.dil.controlsgallery -Out build\android-ab\settings
#>
param(
    [Parameter(Mandatory)] [string] $Tag,
    [Parameter(Mandatory)] [string[]] $Packages,
    [Parameter(Mandatory)] [string] $Out,
    [string] $FontScale = '1.3',
    [int] $Density = 330,
    [int] $SettleSeconds = 4
)
$Out = [IO.Path]::GetFullPath($Out, (Get-Location).Path)
New-Item -ItemType Directory -Force -Path $Out | Out-Null
$font0 = (adb shell settings get system font_scale).Trim()
if (-not $font0 -or $font0 -eq 'null') { $font0 = '1.0' }

function Shot([string] $name) {
    adb shell screencap -p /sdcard/dilshot.png | Out-Null
    adb pull /sdcard/dilshot.png (Join-Path $Out "$name.png") 2>&1 | Out-Null
}
try {
    foreach ($setting in 'default', 'font', 'density') {
        if ($setting -eq 'font') { adb shell settings put system font_scale $FontScale }
        if ($setting -eq 'density') { adb shell wm density $Density | Out-Null }
        Start-Sleep -Seconds 2
        foreach ($p in $Packages) {
            $short = $p.Split('.')[-1]
            adb shell am force-stop $p
            Start-Sleep -Milliseconds 800
            adb logcat -c
            adb shell am start -W -n "$p/android.app.NativeActivity" | Out-Null
            Shot "$short-$setting-early-$Tag"
            Start-Sleep -Seconds $SettleSeconds
            Shot "$short-$setting-settled-$Tag"
            $cfg = adb logcat -d -s dil dilapp dilstart | Select-String 'configuration: \d|first frame shown|started before the window' | ForEach-Object { ($_.Line -replace '^.*?: ', '').Trim() }
            "$short / $setting : " + ($cfg -join ' | ')
            adb shell am force-stop $p
        }
        if ($setting -eq 'font') { adb shell settings put system font_scale $font0 }
        if ($setting -eq 'density') { adb shell wm density reset | Out-Null }
    }
}
finally {
    adb shell settings put system font_scale $font0
    adb shell wm density reset | Out-Null
    adb shell rm -f /sdcard/dilshot.png | Out-Null
}
