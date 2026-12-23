#!/bin/sh
# Turns the phone through its orientations and says, for each, whether the app's buffer took
# the window's new shape: a DIL / rdil app left idle after a rotation can keep drawing at the
# old size, which the compositor then stretches into the new window.
#
#   tools/android-rotation-check.sh <package> [rounds]
#
# The app must be in front, on a page where nothing animates (an animating page draws the
# frames that hide the fault). Auto-rotate is turned off for the run and put back after.
pkg="$1"
rounds="${2:-3}"
[ -n "$pkg" ] || { echo "usage: $0 <package> [rounds]"; exit 1; }
auto=$(adb shell settings get system accelerometer_rotation | tr -d '\r')
user=$(adb shell settings get system user_rotation | tr -d '\r')
adb shell settings put system accelerometer_rotation 0
sleep 2   # the display settles into its own rotation first

buffer() {
    adb shell dumpsys SurfaceFlinger | tr -d '\r' | awk -v p="$pkg/" '
        /^\* Layer/ { on = index($0, "(" p) > 0 }
        on && /geomBufferSize=\[/ { s = $0; sub(/.*geomBufferSize=\[/, "", s); sub(/\].*/, "", s); split(s, v, " "); if (v[3] > 0) last = v[3] "x" v[4] }
        END { print last }'
}

bad=0
n=0
i=0
while [ "$i" -lt "$rounds" ]; do
    for rot in 1 0 3 0; do
        adb shell settings put system user_rotation "$rot"
        sleep 2.5
        b=$(buffer)
        w=${b%x*}; h=${b#*x}
        # what the display did, which is not always what was asked of it
        is=$(adb shell dumpsys window displays | tr -d '\r' | grep -m1 -o 'mCurrentRotation=ROTATION_[0-9]*' | sed 's/.*_//')
        if [ "$is" = 0 ] || [ "$is" = 180 ]; then want=portrait; [ "$w" -lt "$h" ] && ok=ok || ok=STALE
        else want=landscape; [ "$w" -gt "$h" ] && ok=ok || ok=STALE; fi
        [ "$is" = $((rot * 90)) ] || want="$want, asked $((rot * 90)) and is at $is"
        n=$((n + 1))
        if [ "$ok" != ok ]; then
            # looked at again: a layer of the rotation's own animation can outlast the wait
            sleep 2
            b2=$(buffer)
            if [ "$b2" != "$b" ]; then ok="ok (late: was $b)"; b=$b2
            else
                bad=$((bad + 1))
                adb exec-out screencap -p > "rotation-stale-$n.png"
                adb logcat -d -s dilapp dil rdil dilframe | tail -20 > "rotation-stale-$n.log"
                ok="STALE (rotation-stale-$n.png, .log)"
            fi
        fi
        echo "rotation $rot ($want): buffer $b  $ok"
    done
    i=$((i + 1))
done
adb shell settings put system user_rotation "$user"
adb shell settings put system accelerometer_rotation "$auto"
echo "$bad of $n rotations left a buffer of the old shape"
