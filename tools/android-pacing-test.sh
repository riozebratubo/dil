#!/bin/sh
# How a DIL / rdil app's frames are paced on the attached phone when they cost more than
# the display's period: the Windows host's tools/dil-pacing/host-pacing-test.ps1, for Android.
#
#   tools/android-pacing-test.sh <package> [tap-x,tap-y] [costs, in ms] [seconds each]
#
#   tools/android-pacing-test.sh com.example.dilmin 1720,308 "0 10 20 40"
#
# The app is started, tapped at tap-x,tap-y if given (to get to a page with an animation
# running: an idle app shows no frames), and run for a few seconds at each cost -- every
# frame taking that much longer (debug.dil.cost) -- with the divisor on, then off
# (debug.dil.divisor 0). For each it prints
#
#   - how far apart the display showed its frames, from SurfaceFlinger's own record, in
#     refresh periods: "1x 180" is 180 frames a period after the one before. Frames that
#     cannot keep up should all be the same number apart (even), not a mix of two;
#   - the app's own "pace:" line (debug.dil.frames): the divisor, and how far its
#     animations moved in how long -- the two figures should agree.
#
# The properties it sets are cleared when it is done.
pkg="$1"
tap="$2"
costs="${3:-0 10 20 40}"
secs="${4:-4}"
[ -n "$pkg" ] || { echo "usage: $0 <package> [tap-x,tap-y] [costs] [seconds]"; exit 1; }

clear_props() {
    adb shell "setprop debug.dil.cost ''; setprop debug.dil.divisor ''; setprop debug.dil.frames ''" >/dev/null 2>&1
}
trap clear_props EXIT

adb shell setprop debug.dil.frames 1
adb shell "setprop debug.dil.cost ''; setprop debug.dil.divisor ''"
adb shell am force-stop "$pkg"
adb shell monkey -p "$pkg" -c android.intent.category.LAUNCHER 1 >/dev/null 2>&1
sleep 3
if [ -n "$tap" ]; then
    adb shell input tap "${tap%,*}" "${tap#*,}"
    sleep 1
fi
layer=$(adb shell dumpsys SurfaceFlinger --list | tr -d '\r' | grep "^$pkg/" | tail -1)
[ -n "$layer" ] || { echo "no layer of $pkg: is it in front?"; exit 1; }

one() {
    cost="$1"
    div="$2"
    adb shell "setprop debug.dil.cost '$cost'; setprop debug.dil.divisor '$div'"
    sleep 3      # the switches are read a few times a second, and the divisor takes a run of frames
    adb shell "dumpsys SurfaceFlinger --latency-clear '$layer'" >/dev/null 2>&1
    adb logcat -c
    sleep "$secs"
    echo "cost ${cost} ms, divisor ${div:-on}:"
    # (the first line is the refresh period in ns; then desired, actual and ready times per frame)
    adb shell "dumpsys SurfaceFlinger --latency '$layer'" | tr -d '\r' | awk '
        NR==1 { p=$1/1e6; next }
        NF==3 && $2>0 && $2<9e18 { if (last>0) { k=int(($2-last)/1e6/p+0.5); n[k]++; total++ } last=$2 }
        END {
            if (!total) { print "  no frames recorded"; exit }
            printf "  shown (period %.2f ms):", p
            for (k=0;k<=8;k++) if (n[k]) printf "  %dx %d", k, n[k]
            printf "\n"
        }'
    adb logcat -d -s dilframe dilapp | tr -d '\r' | grep -E "pace: |shown every" | tail -2 | sed -E 's/^.*(dilframe|dilapp) *: /  /'
}

for c in $costs; do
    one "$c" ""
    [ "$c" = "0" ] || one "$c" "0"
done
