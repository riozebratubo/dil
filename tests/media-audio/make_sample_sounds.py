"""The sounds samples/audio plays, synthesized here so the
repository carries no recordings of anyone's. Needs numpy and soundfile.

    python tests/media-audio/make_sample_sounds.py      # writes samples/audio/sounds/
"""
import os

import numpy as np
import soundfile as sf

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
OUT = os.path.join(ROOT, 'samples', 'audio', 'sounds')


def env(n, attack, decay_tau, rate):
    t = np.arange(n) / rate
    a = np.minimum(1.0, t / attack) if attack > 0 else np.ones(n)
    return a * np.exp(-t / decay_tau)


def blip(freq, ms, rate=48000, amp=0.6):
    n = int(rate * ms / 1000)
    t = np.arange(n) / rate
    return (amp * np.sin(2 * np.pi * freq * t) * env(n, 0.001, ms / 4000, rate)).astype(np.float32)


def note(freq, seconds, rate, amp=0.25):
    n = int(rate * seconds)
    t = np.arange(n) / rate
    tone = sum(np.sin(2 * np.pi * freq * k * t) / k ** 1.6 for k in range(1, 6))
    return amp * tone * env(n, 0.01, seconds / 2.5, rate)


def tune(rate, seconds, seed):
    rng = np.random.default_rng(seed)
    scale = [261.63, 293.66, 329.63, 392.00, 440.00, 523.25, 587.33, 659.25]
    out = np.zeros(int(rate * seconds))
    step = 0.25
    i = 0
    while (i + 1) * step < seconds:
        f = scale[rng.integers(0, len(scale))]
        n = note(f, step * 2, rate)
        a = int(i * step * rate)
        out[a:a + len(n)] += n[:len(out) - a]
        i += 1
    # A bass line under it, a chord a bar.
    for b, root in enumerate([130.81, 174.61, 196.00, 130.81] * 8):
        a = int(b * 2.0 * rate)
        if a >= len(out):
            break
        n = note(root, 2.0, rate, 0.18)
        out[a:a + len(n)] += n[:len(out) - a]
    out /= max(1e-9, np.max(np.abs(out))) / 0.8
    st = np.stack([out, np.roll(out, int(rate * 0.012))], axis=1)
    return st.astype(np.float32)


def main():
    os.makedirs(OUT, exist_ok=True)
    sf.write(os.path.join(OUT, 'click.wav'), blip(2200, 25), 48000, subtype='PCM_16')
    sf.write(os.path.join(OUT, 'pop.wav'), blip(660, 60, amp=0.7), 48000, subtype='PCM_16')
    sf.write(os.path.join(OUT, 'tick.wav'), blip(1500, 20), 48000, subtype='PCM_16')
    sf.write(os.path.join(OUT, 'tock.wav'), blip(1000, 20), 48000, subtype='PCM_16')
    sf.write(os.path.join(OUT, 'tune.ogg'), tune(44100, 16, 1), 44100, format='OGG', subtype='VORBIS')
    sf.write(os.path.join(OUT, 'tune.mp3'), tune(44100, 16, 2), 44100, format='MP3', subtype='MPEG_LAYER_III')
    sf.write(os.path.join(OUT, 'tune.flac'), tune(48000, 8, 3), 48000, format='FLAC', subtype='PCM_16')
    sf.write(os.path.join(OUT, 'tune.wav'), tune(22050, 6, 4), 22050, subtype='PCM_16')
    for f in sorted(os.listdir(OUT)):
        print(f'{f:12s} {os.path.getsize(os.path.join(OUT, f)):8d} bytes')


if __name__ == '__main__':
    main()
