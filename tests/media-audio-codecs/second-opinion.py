"""Reads audio-codecs.cpp's test.opus and test.mp3 with libsndfile (through
the soundfile package): an independent decoder says they are what they claim.
"""
import sys

import numpy as np
import soundfile as sf

failed = 0


def check(ok, what):
    global failed
    print(("PASS" if ok else "FAIL") + "  " + what)
    failed += not ok


def freq(x, rate):
    x = x[len(x) // 4: len(x) * 3 // 4]
    crossings = np.count_nonzero(np.signbit(x[1:]) != np.signbit(x[:-1]))
    return crossings / 2.0 / (len(x) / rate)


for name, rate_want in (("test.opus", 48000), ("test.mp3", 16000)):
    try:
        data, rate = sf.read(name, dtype="float32")
    except Exception as e:  # noqa: BLE001
        check(False, "%s: libsndfile could not read it: %s" % (name, e))
        continue
    if data.ndim > 1:
        data = data.mean(axis=1)
    seconds = len(data) / rate
    check(rate == rate_want, "%s at %d Hz (%d)" % (name, rate_want, rate))
    check(1.95 < seconds < 2.15, "%s lasts about 2 s (%.3f)" % (name, seconds))
    f = freq(data, rate)
    check(abs(f - 440) < 5, "%s is 440 Hz (%.1f)" % (name, f))
sys.exit(failed)
