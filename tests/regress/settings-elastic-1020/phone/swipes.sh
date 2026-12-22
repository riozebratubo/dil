#!/bin/sh
# Varied swipes on an app's Settings page (landscape, <serial>) with the
# dilflick trace on (adb shell setprop debug.dil.flick 1). Writes the trace to
# $1 (default trace-batch.txt next to this script). Analyse with analyse.py.
S="adb -s ${ANDROID_SERIAL:?set ANDROID_SERIAL to the device}"
OUT=${1:-$(dirname "$0")/trace-batch.txt}
$S logcat -c
# x y0 x1 y1 ms -- starting on switches (x 250), text (x 900), blank (x 1800),
# with sideways drift, at various speeds, both ways.
for g in \
  "250 900 260 400 90" "250 400 250 950 90" \
  "900 900 950 450 150" "900 450 870 950 150" \
  "1800 950 1800 350 60" "1800 350 1800 950 60" \
  "250 950 330 300 200" "250 300 200 950 200" \
  "900 800 900 700 60" "900 700 900 800 60" \
  "1800 900 1700 500 120" "1800 500 1850 900 120" \
  "250 900 250 500 300" "250 500 250 1000 300"
do
  set -- $g
  echo "SWIPE $g" | $S shell log -t dilflick -p i
  $S shell input swipe $1 $2 $3 $4 $5
  sleep 1.8
done
$S logcat -d -s dilflick:I > "$OUT"
echo "wrote $OUT"
