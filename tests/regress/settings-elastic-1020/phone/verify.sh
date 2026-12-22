#!/bin/sh
# Settings page, landscape, <serial>, every cache on: fling into the end (and
# into the start), capture at rest, wake one more frame, capture again. With
# the stale-recording bug the first capture shows the bounce's last drawn
# frame (past the end); fixed, both captures show the same list. Compares the
# list region without the scrollbar strip.
S="adb -s ${ANDROID_SERIAL:?set ANDROID_SERIAL to the device}"
cd "$(dirname "$0")"
for rep in 1 2 3 4; do
  for dir in end start; do
    if [ $dir = end ]; then
      $S shell input swipe 1800 600 1800 950 60; sleep 2
      $S shell input swipe 1800 950 1800 450 60
    else
      $S shell input swipe 1800 950 1800 600 60; sleep 2
      $S shell input swipe 1800 450 1800 950 60
    fi
    sleep 2.5
    $S exec-out screencap -p > v-$dir-$rep-a.png
    $S shell input keyevent KEYCODE_SHIFT_LEFT
    sleep 1
    $S exec-out screencap -p > v-$dir-$rep-b.png
    python -I -c "
from PIL import Image, ImageChops
box=(160,420,2200,1080)
a=Image.open('v-$dir-$rep-a.png').convert('RGB').crop(box); b=Image.open('v-$dir-$rep-b.png').convert('RGB').crop(box)
print('$dir $rep', ImageChops.difference(a,b).getbbox())"
  done
done
