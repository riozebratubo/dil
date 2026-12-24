<#
.SYNOPSIS
    Leaving a DIL / rdil app on the attached phone and coming back, many ways,
    with a check after each: the process is the same one, the screen shows what
    it showed at the start, and the log has none of the host's complaints.

.DESCRIPTION
    The app is started cold on its first page, which must be still (nothing
    animating) -- samples\gfx is. Then, each followed by a picture compared with
    the first one over the app's own area:

      home         Home and back, -Rounds times
      recents      the recents screen and back, 20 times quickly, with
                   `dumpsys meminfo` before and after
      sleep        the screen off and on with the app in front
      rotate-bg    turned while the app is behind, then back, and returned to
      second       a second instance of the activity, and switching between
      split        split screen through the shell, if this system lets adb

    Auto-rotate is turned off for the run and put back. A step that cannot be
    done on this phone says so and is not counted as a failure.

.EXAMPLE
    tools\android-lifecycle-check.ps1 -Package com.example.dil.gfx
    tools\android-lifecycle-check.ps1 -Package com.example.rdil.gfx -Tags rdil
#>
param(
    [Parameter(Mandatory)] [string] $Package,
    [string] $Activity = 'android.app.NativeActivity',
    [string[]] $Tags = @('dilapp', 'dilstart', 'dilframe', 'dil'),
    [int] $Rounds = 5,
    [string] $Out = 'build\android-lifecycle',
    [string[]] $Steps = @('home', 'recents', 'sleep', 'rotate-bg', 'second', 'split')
)
$Out = [IO.Path]::GetFullPath($Out, (Get-Location).Path)
New-Item -ItemType Directory -Force -Path $Out | Out-Null
$script:bad = 0
$comp = "$Package/$Activity"

function Shot([string] $name) {
    adb shell screencap -p /sdcard/dilshot.png | Out-Null
    $f = Join-Path $Out "$name.png"
    adb pull /sdcard/dilshot.png $f 2>&1 | Out-Null
    return $f
}
# The app's own area of two pictures (the status and navigation bars change on their own).
function Same([string] $a, [string] $b) {
    $r = python -c "import sys; from PIL import Image, ImageChops; a=Image.open(sys.argv[1]).convert('RGB'); b=Image.open(sys.argv[2]).convert('RGB'); w,h=a.size; m=int(0.06*max(w,h)); box=(m,m,w-m,h-m); d=ImageChops.difference(a.crop(box),b.crop(box)).getbbox() if a.size==b.size else 'size'; print('same' if d is None else 'differs %s' % (d,))" $a $b
    return "$r"
}
function Pid_ { (adb shell pidof $Package | Out-String).Trim() }
function Front { adb shell am start -n $comp | Out-Null; Start-Sleep -Milliseconds 1800 }
function Complaints {
    $log = adb logcat -d -s @Tags
    @($log | Select-String 'did not outlive the window|was not shown \(EGL|could not|failed|lost' | ForEach-Object { ($_.Line -replace '^\S+ \S+ +\d+ +\d+ ', '').Trim() })
}
function Check([string] $step, [string] $pic) {
    $same = Same $script:ref $pic
    $pidNow = Pid_
    $said = Complaints
    $ok = ($same -eq 'same') -and ($pidNow -eq $script:pid0) -and ($said.Count -eq 0)
    if (-not $ok) { ++$script:bad }
    '{0,-12} {1}  picture {2}, process {3}{4}' -f $step, $(if ($ok) { 'ok  ' } else { 'FAIL' }), $same,
        $(if ($pidNow -eq $script:pid0) { 'kept' } else { "was $($script:pid0), is '$pidNow'" }),
        $(if ($said.Count) { ', log: ' + (($said | Select-Object -Unique -First 4) -join ' | ') } else { '' })
    adb logcat -c
}
function Mem {
    $m = adb shell dumpsys meminfo $Package
    $pick = { param($k) (($m | Select-String "^\s*$k\s+(\d+)" | Select-Object -First 1).Matches.Groups[1].Value) }
    'EGL mtrack {0} kB, GL mtrack {1} kB, native heap {2} kB, total PSS {3} kB' -f (& $pick 'EGL mtrack'), (& $pick 'GL mtrack'), (& $pick 'Native Heap'), (& $pick 'TOTAL PSS:')
}

$auto = (adb shell settings get system accelerometer_rotation | Out-String).Trim()
$user = (adb shell settings get system user_rotation | Out-String).Trim()
# Upright throughout: the launcher is upright whatever the phone is told, and an app come back
# to from it takes its shape.
$rot0 = 0
adb shell settings put system accelerometer_rotation 0
adb shell settings put system user_rotation $rot0
Start-Sleep 3
try {
    adb shell am force-stop $Package
    Start-Sleep 1
    adb logcat -c
    adb shell am start -W -n $comp | Out-Null
    Start-Sleep 4
    $script:pid0 = Pid_
    $script:ref = Shot 'ref'
    "started, process $($script:pid0); $(Mem)"
    adb logcat -c

    if ($Steps -contains 'home') {
        for ($i = 0; $i -lt $Rounds; ++$i) { adb shell input keyevent 3; Start-Sleep -Milliseconds 1500; Front }
        Start-Sleep 1
        Check 'home' (Shot 'home')
    }
    if ($Steps -contains 'recents') {
        $before = Mem
        for ($i = 0; $i -lt 20; ++$i) { adb shell input keyevent 187; Start-Sleep -Milliseconds 450; adb shell am start -n $comp | Out-Null; Start-Sleep -Milliseconds 450 }
        Start-Sleep 3
        Check 'recents x20' (Shot 'recents')
        "             before: $before"
        "             after:  $(Mem)"
    }
    if ($Steps -contains 'sleep') {
        adb shell input keyevent 223; Start-Sleep 3
        adb shell input keyevent 224; Start-Sleep 3
        adb shell wm dismiss-keyguard | Out-Null; Start-Sleep 2
        Check 'sleep/wake' (Shot 'sleep')
    }
    if ($Steps -contains 'rotate-bg') {
        $other = ($rot0 + 1) % 4
        adb shell input keyevent 3; Start-Sleep 2
        adb shell settings put system user_rotation $other; Start-Sleep 3
        Front; Start-Sleep 2
        $turned = Shot 'rotated-behind'
        "rotate-bg    turned to $($other * 90) while behind: $turned (look at it: the page in the other shape, not stretched)"
        adb shell input keyevent 3; Start-Sleep 2
        adb shell settings put system user_rotation $rot0; Start-Sleep 3
        Front; Start-Sleep 2
        Check 'rotate-bg' (Shot 'rotate-back')
    }
    if ($Steps -contains 'second') {
        # FLAG_ACTIVITY_NEW_TASK | FLAG_ACTIVITY_MULTIPLE_TASK: another instance in a task of its own.
        adb shell am start -n $comp -f 0x18000000 | Out-Null; Start-Sleep 3
        $tasks = @(adb shell am stack list | Select-String "taskId=(\d+): $([regex]::Escape($comp))" | ForEach-Object { $_.Matches.Groups[1].Value })
        if ($tasks.Count -lt 2) { "second       not done: the system did not start a second instance (tasks: $($tasks -join ','))" }
        else {
            Check 'second (new)' (Shot 'second-new')
            for ($i = 0; $i -lt 3; ++$i) {
                foreach ($t in $tasks) { adb shell am task focus $t 2>&1 | Out-Null; adb shell cmd activity task focus $t 2>&1 | Out-Null; Start-Sleep -Milliseconds 1800 }
            }
            # The older one first: replaced, it draws nothing (its window is empty), and what is
            # asked of it is that the newer one is whole when it comes back.
            $older = ($tasks | Sort-Object { [int]$_ })[0]
            $newer = ($tasks | Sort-Object { [int]$_ })[-1]
            adb shell am task focus $older 2>&1 | Out-Null; Start-Sleep 2
            "second older t$older in front: picture $(Same $script:ref (Shot "second-older")) (a replaced instance's window is empty)"
            adb shell am task focus $newer 2>&1 | Out-Null; Start-Sleep 2
            Check "second newer" (Shot "second-newer")
        }
    }
    if ($Steps -contains 'split') {
        $task = (adb shell am stack list | Select-String "taskId=(\d+): $([regex]::Escape($comp))" | Select-Object -First 1).Matches.Groups[1].Value
        $r = adb shell dumpsys activity service SystemUIService WMShell splitscreen moveToSideStage $task 1 2>&1 | Out-String
        Start-Sleep 3
        $multi = adb shell dumpsys window displays | Select-String 'mInSplitScreen=true|multi-window|isMultiWindowMode:true' | Select-Object -First 1
        $pic = Shot 'split'
        if (-not $multi) { "split        not done: the shell did not put the task in split screen here ($($r.Trim() -replace '\s+', ' '))" }
        else {
            "split        entered: $pic"
            # the divider dragged, both ways
            $size = (adb shell wm size | Select-String '(\d+)x(\d+)' | Select-Object -Last 1).Matches.Groups
            adb shell dumpsys activity service SystemUIService WMShell splitscreen setSideStagePosition 0 2>&1 | Out-Null; Start-Sleep 2
            adb shell dumpsys activity service SystemUIService WMShell splitscreen setSideStagePosition 1 2>&1 | Out-Null; Start-Sleep 2
            Shot 'split-moved' | Out-Null
            adb shell dumpsys activity service SystemUIService WMShell splitscreen removeFromSideStage $task 2>&1 | Out-Null
            adb shell input keyevent 3; Start-Sleep 2
            Front; Start-Sleep 2
            Check 'split' (Shot 'split-left')
        }
    }
    "$($script:bad) step(s) failed; pictures in $Out"
}
finally {
    adb shell settings put system user_rotation $user
    adb shell settings put system accelerometer_rotation $auto
    adb shell rm -f /sdcard/dilshot.png | Out-Null
}
exit $script:bad
