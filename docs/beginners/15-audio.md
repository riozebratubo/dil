# 15. Audio: dil::audio

**Module:** `dil/audio` — play sounds and music, record the microphone, make
sound from code. **Switch it on:** `AUDIO` in `dil_app()`, plus a word per
extra format.

## Before you start

```cmake
dil_app(
    ...
    AUDIO mp3 ogg         # AUDIO alone plays WAV; add mp3, ogg, flac, opus, record as needed
    ASSETS ${CMAKE_CURRENT_SOURCE_DIR}/sounds ${CMAKE_CURRENT_SOURCE_DIR}/music)
```

- Each word adds only what it needs: `AUDIO` alone (WAV) costs about 30 KB;
  `mp3` adds 24 KB, `ogg` 26 KB, `flac` 40 KB.
- `record` adds the microphone (and its Android permission).
- `ASSETS` packs folders of sound files into the app. The folder must sit
  next to (or under) your `.dil` file, and a file in it is named by its path
  from there: `sounds/click.wav`.

Without `AUDIO`, writing `Audio { }` in a `.dil` is an error that tells you to
add the word.

## A click: SoundEffect

For short sounds — a tap, a ding — use `SoundEffect`. The sound is loaded once
and each `play()` starts a fresh copy, so quick taps overlap instead of cutting
each other off:

```dil
Clicker : Column {
    SoundEffect { id: click; source: "sounds/click.wav" }
    Button { text: "Tap"; onClicked: { click.play() } }
}
```

## Music: Audio

For longer sounds — music, a podcast — use `Audio`. It reads the file a little
at a time, and has play, pause, seek and position:

```dil
Jukebox : ColumnLayout {
    Audio {
        id: music
        source: "music/theme.ogg"
        loops: Audio.Infinite
        volume: 0.8
        onFocusLost: { music.pause() }      // another app started playing
    }

    Button {
        text: music.playing ? "Pause" : "Play"
        onClicked: { music.toggle() }
    }
    Slider {
        Layout.fillWidth: true
        to: music.duration                  // milliseconds
        value: music.position
        onMoved: { music.seek(value) }
    }
    Label { text: "{Math.round(music.position / 1000)} s of {Math.round(music.duration / 1000)} s" }
}
```

`playing`, `position`, `duration` and `status` update by themselves, so the
button label and the slider follow the music with no code.

**Audio focus.** On a phone, only one app should play at a time. When another
app starts (or a call comes in), your `Audio` gets `focusLost`. Nothing pauses
by itself — you decide, as `onFocusLost` does here.

## Recording

With `AUDIO record`:

```dil
Memo : Column {
    AudioRecorder {
        id: rec
        outputLocation: "memo.wav"          // in the app's own folder
    }
    Button {
        text: rec.recording ? "Stop" : "Record"
        onClicked: { if (rec.recording) { rec.stop() } else { rec.record() } }
    }
    ProgressBar { value: rec.level }        // a live loudness meter, 0..1
}
```

`record()` asks for the microphone permission the first time.

## Sound from code

For a synthesiser, a metronome or a tuner, C++ can fill the speaker's buffer
directly. The function runs on a special high-priority audio thread, many
times a second:

```cpp checked
#include "dil/audio/dil_audio.h"
#include <cmath>

// Keep what this returns: dropping it stops the sound.
dil::audio::Out start_tone()
{
    double phase = 0;
    return dil::audio::Out::open({}, [phase](float* out, int frames, int channels) mutable {
        const double step = 2 * 3.14159265 * 440.0 / dil::audio::callback_rate();   // an A, 440 Hz
        for (int i = 0; i < frames; ++i, phase += step)
            for (int c = 0; c < channels; ++c)
                out[i * channels + c] = 0.2f * (float)std::sin(phase);
    });
}
```

The one rule on the audio thread: **be quick**. No waiting on locks, no
memory allocation, no files. Anything slow there is heard as a click.

## Going further

- [Audio guide](../AUDIO.md) — effects, music, focus, recording, encoding MP3
  and Opus, latency
- `samples/audio` — the sample and device check
- [Audio reference](../../dil/README.md#audio)

## Next

[16. Notifications](16-notifications.md)
