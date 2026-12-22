#!/bin/sh
# For each DIL debug switch (none, cache, dyncache, partial, fast): turn it off,
# fling the Settings page into its end, capture the screen at rest, and compare
# with rest-d.png (the page correctly at its end). Prints the diff box per run;
# "None" means the screen showed the settled position.
S="adb -s ${ANDROID_SERIAL:?set ANDROID_SERIAL to the device}"
cd "$(dirname "$0")"
for sw in none cache dyncache partial fast; do
  for rep in 1 2; do
    [ "$sw" != none ] && $S shell setprop debug.dil.$sw 0
    $S shell input keyevent KEYCODE_SHIFT_LEFT
    sleep 0.5
    $S shell input swipe 1800 600 1800 950 60
    sleep 2
    $S shell input swipe 1800 950 1800 450 60
    sleep 2
    $S exec-out screencap -p > ab-$sw-$rep.png
    [ "$sw" != none ] && $S shell setprop debug.dil.$sw 1
    python -I -c "
from PIL import Image, ImageChops
a=Image.open('ab-$sw-$rep.png').convert('RGB'); b=Image.open('rest-d.png').convert('RGB')
print('$sw $rep', ImageChops.difference(a,b).getbbox())"
  done
done
