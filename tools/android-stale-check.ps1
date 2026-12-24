<#
.SYNOPSIS
    Looks for stale pixels left by partial redraw (P14) in a DIL / rdil app on
    the attached phone: after each action the screen is photographed, the app is
    left and returned to -- a new window, so a frame drawn whole, with nothing
    else changed -- and photographed again. The two must be the same picture.

.DESCRIPTION
    The app must be in front already. Each -Actions entry is one `adb shell
    input` command line ("swipe 540 1800 540 900 600", "tap 300 400",
    "text hello"), run in order; after each, the two pictures are compared over
    the app's own area. Something that animates on its own (a spinner, a
    caret) shows as a small difference where it is: the box is printed, look
    at the pictures (<Out>\<n>-partial.png, <n>-whole.png).

.EXAMPLE
    tools\android-stale-check.ps1 -Package com.example.dil.controlsgallery -Actions 'swipe 540 1800 540 900 600', 'tap 300 700'
#>
param(
    [Parameter(Mandatory)] [string] $Package,
    [Parameter(Mandatory)] [string[]] $Actions,
    [string] $Activity = 'android.app.NativeActivity',
    [string] $Out = 'build\android-stale',
    [int] $First = 0,
    # Rows of the picture left out at its top and bottom (a clock, a frame counter): pixels.
    [int] $Top = -1,
    [int] $Bottom = -1,
    [switch] $NoLeave      # only the picture after each action, no leave-and-return
)
$Out = [IO.Path]::GetFullPath($Out, (Get-Location).Path)
New-Item -ItemType Directory -Force -Path $Out | Out-Null
function Shot([string] $name) {
    adb shell screencap -p /sdcard/dilshot.png | Out-Null
    $f = Join-Path $Out "$name.png"
    adb pull /sdcard/dilshot.png $f 2>&1 | Out-Null
    return $f
}
$bad = 0
$n = $First
foreach ($a in $Actions) {
    adb shell input ($a.Split(' '))
    Start-Sleep -Milliseconds 1800
    $p = Shot "$n-partial"
    if ($NoLeave) { "{0,2} {1,-34} {2}" -f $n, $a, $p; ++$n; continue }
    adb shell input keyevent 3
    Start-Sleep -Milliseconds 1200
    adb shell am start -n "$Package/$Activity" 2>&1 | Out-Null
    Start-Sleep -Milliseconds 1800
    $w = Shot "$n-whole"
    $r = python -c "import sys; from PIL import Image, ImageChops; a=Image.open(sys.argv[1]).convert('RGB'); b=Image.open(sys.argv[2]).convert('RGB'); w,h=a.size; m=int(0.06*max(w,h)); t=int(sys.argv[3]); u=int(sys.argv[4]); t=m if t<0 else t; u=m if u<0 else u; m=t; d=ImageChops.difference(a.crop((0,t,w,h-u)),b.crop((0,t,w,h-u))); bb=d.getbbox(); print('same' if bb is None else 'DIFFERS %d px in %s (rows from %d)' % (d.convert('L').point(lambda v: 255 if v else 0).histogram()[255], bb, m))" $p $w $Top $Bottom
    if ("$r" -ne 'same') { ++$bad }
    "{0,2} {1,-34} {2}" -f $n, $a, $r
    ++$n
}
adb shell rm -f /sdcard/dilshot.png | Out-Null
"$bad action(s) left a picture that a whole redraw changed; pictures in $Out"
