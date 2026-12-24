<#
.SYNOPSIS
    Frame times of a DIL / rdil app on the attached phone while a list is
    flung: the app's own frame log (debug.dil.frames) summed over the run --
    frames, slow frames, the average and worst build, the worst GPU and swap.
    For comparing two builds of one app: run it on each.

.DESCRIPTION
    The app is started, -Taps are tapped in order (to reach the page), then
    the list is flung -Flings times with the swipe given, and the "frames N
    slow S build avg A max M gpu max G swap max W" lines the app logged
    meanwhile are added up. The property is cleared when it ends.

.EXAMPLE
    tools\android-scroll-times.ps1 -Package com.example.dilmin -Taps '160,808' -Swipe '540 1700 540 1150 120'
#>
param(
    [Parameter(Mandatory)] [string] $Package,
    [string] $Activity = 'android.app.NativeActivity',
    [string[]] $Taps = @(),
    [string] $Swipe = '540 1700 540 1150 120',
    [int] $Flings = 10,
    [string[]] $Tags = @('dilframe')
)
adb shell setprop debug.dil.frames 1
try {
    adb shell am force-stop $Package
    adb shell am start -W -n "$Package/$Activity" | Out-Null
    Start-Sleep 3
    foreach ($t in $Taps) { adb shell input tap ($t.Split(',')); Start-Sleep -Milliseconds 1500 }
    adb logcat -c
    for ($i = 0; $i -lt $Flings; ++$i) { adb shell input swipe ($Swipe.Split(' ')); Start-Sleep -Milliseconds 700 }
    Start-Sleep 2
    $frames = 0; $slow = 0; $sum = 0.0; $bmax = 0.0; $gmax = 0.0; $smax = 0.0; $cmax = 0.0
    foreach ($l in (adb logcat -d -s @Tags)) {
        if ("$l" -match 'frames (\d+) slow (\d+) build avg ([\d.]+) max ([\d.]+) gpu max ([\d.]+) swap max ([\d.]+) cpu max ([\d.]+)') {
            $n = [int]$Matches[1]
            $frames += $n; $slow += [int]$Matches[2]; $sum += $n * [double]$Matches[3]
            $bmax = [Math]::Max($bmax, [double]$Matches[4]); $gmax = [Math]::Max($gmax, [double]$Matches[5])
            $smax = [Math]::Max($smax, [double]$Matches[6]); $cmax = [Math]::Max($cmax, [double]$Matches[7])
        }
    }
    if (-not $frames) { 'no frame log lines: is the page the one with the list?' }
    else { 'frames {0}, slow {1}, build avg {2:N2} ms, build max {3:N2}, gpu max {4:N2}, swap max {5:N2}, cpu max {6:N2}' -f $frames, $slow, ($sum / $frames), $bmax, $gmax, $smax, $cmax }
}
finally { adb shell "setprop debug.dil.frames ''" }
