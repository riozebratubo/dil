"""The reference files the decode suite reads.

Makes test signals, encodes them with libsndfile (pip install soundfile) as
WAV in every sample format the WAV decoder claims, FLAC (16 and 24 bit),
Ogg Vorbis and MP3, and decodes each encoded file back with libsndfile into
raw interleaved float32 (<name>.f32) -- the known-good PCM that dil::audio's
decoders are compared with (exactly for WAV and FLAC, by SNR for the lossy
two). refs.txt lists name, rate, channels, frames and the check to apply.

    python tests/media-audio/make_refs.py            # writes tests/media-audio/refs/
"""
import os
import sys

import numpy as np
import soundfile as sf

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, 'refs')


def signal(rate, seconds, channels, seed):
    """A chirp, a steady tone and a little noise: every band gets exercised."""
    rng = np.random.default_rng(seed)
    n = int(rate * seconds)
    t = np.arange(n) / rate
    f0, f1 = 60.0, min(16000.0, rate * 0.45)
    chirp = np.sin(2 * np.pi * (f0 * t + (f1 - f0) * t * t / (2 * seconds)))
    tone = np.sin(2 * np.pi * 997.0 * t)
    out = np.zeros((n, channels), dtype=np.float64)
    for c in range(channels):
        noise = rng.uniform(-1, 1, n)
        out[:, c] = 0.45 * chirp + 0.3 * (tone if c == 0 else np.roll(tone, 37)) + 0.05 * noise
    # Fade the ends, so a lossy encoder's padding has nothing to smear.
    fade = min(n // 10, int(rate * 0.02))
    ramp = np.linspace(0, 1, fade)
    out[:fade] *= ramp[:, None]
    out[-fade:] *= ramp[::-1][:, None]
    return out.astype(np.float32)


def main():
    os.makedirs(OUT, exist_ok=True)
    cases = []

    def add(name, data, rate, fmt, subtype, check):
        path = os.path.join(OUT, name)
        sf.write(path, data, rate, format=fmt, subtype=subtype)
        back, r = sf.read(path, dtype='float32', always_2d=True)
        assert r == rate
        back.astype('<f4').tofile(path + '.f32')
        cases.append((name, rate, back.shape[1], back.shape[0], check))
        print(f'{name:22s} {rate:6d} Hz {back.shape[1]} ch {back.shape[0]:7d} frames  {os.path.getsize(path):8d} bytes')

    st44 = signal(44100, 2.0, 2, 1)
    mo48 = signal(48000, 1.5, 1, 2)
    st22 = signal(22050, 1.0, 2, 3)

    add('s16.wav', st44, 44100, 'WAV', 'PCM_16', 'exact')
    add('s24.wav', st44, 44100, 'WAV', 'PCM_24', 'exact')
    add('s32.wav', st44, 44100, 'WAV', 'PCM_32', 'exact')
    add('f32.wav', st44, 44100, 'WAV', 'FLOAT', 'exact')
    add('f64.wav', st44, 44100, 'WAV', 'DOUBLE', 'exact')
    add('u8.wav', mo48, 48000, 'WAV', 'PCM_U8', 'exact')
    add('ext16.wav', st44, 44100, 'WAVEX', 'PCM_16', 'exact')
    add('mono16.wav', mo48, 48000, 'WAV', 'PCM_16', 'exact')
    add('s16.flac', st44, 44100, 'FLAC', 'PCM_16', 'exact')
    add('s24.flac', mo48, 48000, 'FLAC', 'PCM_24', 'exact')
    add('st22.flac', st22, 22050, 'FLAC', 'PCM_16', 'exact')
    add('st44.ogg', st44, 44100, 'OGG', 'VORBIS', 'snr40')
    add('mono48.ogg', mo48, 48000, 'OGG', 'VORBIS', 'snr40')
    add('st44.mp3', st44, 44100, 'MP3', 'MPEG_LAYER_III', 'snr30')
    add('mono48.mp3', mo48, 48000, 'MP3', 'MPEG_LAYER_III', 'snr30')

    with open(os.path.join(OUT, 'refs.txt'), 'w', newline='\n') as f:
        f.write('# name rate channels frames check -- made by make_refs.py with libsndfile '
                + sf.__libsndfile_version__ + '\n')
        for c in cases:
            f.write(' '.join(str(x) for x in c) + '\n')
    return 0


if __name__ == '__main__':
    sys.exit(main())
