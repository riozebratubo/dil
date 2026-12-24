#!/bin/sh
# Cold starts of a DIL / rdil app on the attached phone: the app is stopped and
# started <runs> times, and for each start the host's own figures are printed --
# "first frame shown N ms after the app started" (tag dilstart) and, when the
# renderer came up before the window, "the renderer was started before the
# window came (N ms)". The medians come last.
#
#   tools/android-cold-start.sh <package> [runs] [activity]
#
#   tools/android-cold-start.sh com.example.dil.gfx 7
pkg="$1"
runs="${2:-5}"
act="${3:-android.app.NativeActivity}"
[ -n "$pkg" ] || { echo "usage: $0 <package> [runs] [activity]"; exit 1; }

apps=""
procs=""
i=0
while [ "$i" -lt "$runs" ]; do
    i=$((i + 1))
    adb shell am force-stop "$pkg"
    sleep 1
    adb logcat -c
    adb shell am start -n "$pkg/$act" >/dev/null 2>&1
    sleep 4
    log=$(adb logcat -d -s dilapp dilstart dil rdil)
    line=$(echo "$log" | grep 'first frame shown' | head -1 | tr -d '\r')
    early=$(echo "$log" | grep 'started before the window came' | head -1 | sed 's/.*came (\(.*\)).*/\1/' | tr -d '\r')
    a=$(echo "$line" | sed -n 's/.*first frame shown \([0-9.]*\) ms after the app started.*/\1/p')
    p=$(echo "$line" | sed -n 's/.*, \([0-9.]*\) ms after the process started.*/\1/p')
    echo "run $i: app ${a:-?} ms, process ${p:-?} ms, early renderer: ${early:-no}"
    [ -n "$a" ] && apps="$apps $a"
    [ -n "$p" ] && procs="$procs $p"
done
median() { tr ' ' '\n' | grep . | sort -n | awk '{ v[NR] = $1 } END { if (NR) print v[int((NR + 1) / 2)]; else print "?" }'; }
echo "median: app $(echo "$apps" | median) ms, process $(echo "$procs" | median) ms"
