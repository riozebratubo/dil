#!/bin/sh
# How long a DIL / rdil app's frames wait between being queued and being shown, from
# SurfaceFlinger's own record, with the app's frame log beside it.
#
#   tools/android-frame-latency.sh <package> [seconds]
#
# The app must be in front and drawing (an animation running): an idle app queues nothing.
# Prints queue->present per frame (mean, min, max) and the last "dilframe" lines.
# `adb shell setprop debug.dil.frames 1` first, for the frame log.
pkg="$1"
secs="${2:-3}"
[ -n "$pkg" ] || { echo "usage: $0 <package> [seconds]"; exit 1; }
layer=$(adb shell dumpsys SurfaceFlinger --list | tr -d '\r' | grep "^$pkg/" | tail -1)
[ -n "$layer" ] || { echo "no layer of $pkg: is it in front?"; exit 1; }
adb shell "dumpsys SurfaceFlinger --latency-clear '$layer'" >/dev/null 2>&1
adb logcat -c
sleep "$secs"
adb shell "dumpsys SurfaceFlinger --latency '$layer'" | tr -d '\r' | awk '
    NF==3 && $1>0 && $2>0 && $2<9e18 { d=($2-$1)/1e6; s+=d; n++; if(n==1||d<lo)lo=d; if(d>hi)hi=d }
    END { if(n) printf "queue->present: mean %.1f ms, min %.1f, max %.1f over %d frames\n", s/n, lo, hi, n; else print "no frames recorded" }'
adb logcat -d -s dilframe | tr -d '\r' | grep -E "frames [0-9]" | tail -4 | cut -c50-260
