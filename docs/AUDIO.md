# Audio in DIL

A guide to `dil::audio`: playing sound effects and music, recording the
microphone, keeping and sharing recordings, and making sound in C++ — from a
button that clicks to a synthesizer on the audio thread.

The guide builds one app, **Tapes**, a step at a time. Each step adds one idea
and ends with code that compiles; the finished app is
[`samples/audioguide`](../samples/audioguide):

| page | what it shows | step |
| --- | --- | --- |
| Pads | `SoundEffect`: a soundboard, presses that overlap | 1, 2 |
| Music | `Audio`: a player, seeking, volume, loops, audio focus handled properly | 3, 4 |
| Memos | `AudioRecorder`, a C++ model, Opus encoding on a worker, sharing as MP3 | 5, 6 |
| Tone | a `dil::audio::Voice` rendered on the audio thread; latency and what the device granted | 7, 8 |

```powershell
.\build.ps1 samples\audioguide -Install            # Android
.\build.ps1 samples\audioguide -Platform windows   # Windows
```

| Pads | Music | Memos | Tone |
| --- | --- | --- | --- |
| ![Pads](images/audio/pads.png) | ![Music](images/audio/music.png) | ![Memos](images/audio/memos.png) | ![Tone](images/audio/tone.png) |

*(The desktop preview, Material style. The preview of this particular app needs
the workaround in [Troubleshooting](#17-troubleshooting); the app itself builds
as is.)*

The reference for everything here is the "Audio" section of
[`dil/README.md`](../dil/README.md#audio), and the headers themselves:
[`dil/audio/dil_audio.h`](../dil/audio/dil_audio.h) (streams, mixer, decoders,
Player, Clip, Recorder, focus), [`dil/audio/dil_audio_codec.h`](../dil/audio/dil_audio_codec.h)
(Opus and MP3 encoders, whole-file decoding, conversion) and
[`dil/controls/audio/`](../dil/controls/audio) (the elements). When this guide and
the code disagree, the code wins — please fix the guide.

---

## Contents

1. [The shape of it](#1-the-shape-of-it)
2. [Turning audio on](#2-turning-audio-on)
3. [Step 1 — the first sound](#3-step-1--the-first-sound)
4. [Step 2 — a soundboard](#4-step-2--a-soundboard)
5. [Step 3 — music](#5-step-3--music)
6. [Sources and formats](#6-sources-and-formats)
7. [Step 4 — audio focus and interruptions](#7-step-4--audio-focus-and-interruptions)
8. [Step 5 — recording](#8-step-5--recording)
9. [Step 6 — the C++ side: keeping, encoding and sharing memos](#9-step-6--the-c-side-keeping-encoding-and-sharing-memos)
10. [Step 7 — making sound in C++: voices on the mixer](#10-step-7--making-sound-in-c-voices-on-the-mixer)
11. [Step 8 — latency, buffers and the shared stream](#11-step-8--latency-buffers-and-the-shared-stream)
12. [Raw streams: `Out` and `In`](#12-raw-streams-out-and-in)
13. [Player, Clip and Recorder without elements](#13-player-clip-and-recorder-without-elements)
14. [The app in the background](#14-the-app-in-the-background)
15. [Testing audio](#15-testing-audio)
16. [Platforms](#16-platforms)
17. [Troubleshooting](#17-troubleshooting)
18. [Quick reference](#18-quick-reference)

---

## 1. The shape of it

`dil::audio` has two layers, so that a button click and a synthesizer are both
at home:

```
   .dil elements             Audio   MediaPlayer   SoundEffect      AudioRecorder
                               \         |            |                  |
   C++ objects               Player (streamed)    Clip (preloaded)    Recorder (to WAV)
                                 \                  /                    |
   the mixer                     mixer: voices, gains, ramps,            |
                                 resampling  <-- your own Voice          |
                                       |                                 |
   streams                            Out  <-- or your own Out          In  <-- or your own In
                                       |                                 |
   backends                AAudio / OpenSL ES, WASAPI, CoreAudio, PipeWire / PulseAudio / ALSA
```

- **The elements** are what a screen writes. They are *native objects*: in the
  tree, not in the picture (like a `Timer`), built with the component that
  writes them and destroyed with it — a page that goes takes its sounds with it.
- **The mixer** is one shared output stream that every element plays through.
  Each sound is a *voice* with its own gain, pause and sample rate; the mixer
  resamples, sums, and ramps gain changes so nothing clicks.
- **`Out` and `In`** are the raw callback streams. You fill (or read)
  interleaved float frames on a high-priority thread the backend owns. A
  synthesizer that wants the device to itself opens its own `Out`.

Three threads matter, and every API says which one it runs on:

| thread | who runs there | rules |
| --- | --- | --- |
| the **frame thread** | every `.dil` handler, every `on_...` callback in `dil_audio.h`, `dil::post`, `dil::after` | the only thread that may touch a screen, a global or a model |
| the **audio thread** | `Out`/`In` callbacks, `Voice::pull()` | no locks, no allocation, no I/O, no logging. Talk to it through atomics |
| **worker threads** | the decoders (Player's look-ahead, Clip's load, Recorder's writer) — and yours, for encoding | anything; hand results back with `dil::post` |

---

## 2. Turning audio on

Audio is **opt-in**. An app that does not ask links none of it, and dilc does
not even know the elements. Ask in `dil_app()`:

```cmake
dil_app(
    SOURCES main.cpp
    DIL     ${CMAKE_CURRENT_SOURCE_DIR}/ui/tapes.dil
    ASSETS  ${CMAKE_CURRENT_SOURCE_DIR}/ui/sounds
    AUDIO   mp3 ogg flac opus mp3enc record)
```

`AUDIO` alone gives WAV, the mixer, the streams and `Audio`, `MediaPlayer`,
`SoundEffect`. Each word after it adds one thing and links nothing unless named:

| word | adds | cost on arm64 (`libmain.so`, stripped) |
| --- | --- | --- |
| `AUDIO` | streams, mixer, WAV, the elements; Android's focus listener | 30 KB for a `SoundEffect` alone, 47 KB for an `Audio`, 55 KB both |
| `mp3` | MP3 decoding (minimp3) | 24 KB |
| `ogg` | Ogg Vorbis decoding (stb_vorbis) | 26 KB |
| `flac` | FLAC decoding, native and in Ogg (dr_flac) | 40 KB |
| `opus` | Ogg Opus: decoding (Player/Clip/elements play `.opus`) **and** `encode_opus()` — libopus 1.5.2, vendored, BSD | — |
| `mp3enc` | `encode_mp3()` — shine 3.1.1, vendored, **LGPL-2.0** | — |
| `record` | `AudioRecorder`, `dil::audio::In`, `Recorder`; merges `RECORD_AUDIO` into the Android manifest | 11 KB |
| `opensl` | an OpenSL ES backend for Android 7 (API 24/25 have no AAudio) | 2 KB and `libOpenSLES.so` |

The sizes are `tests/media-audio/size-variants.ps1`'s; `opus` and `mp3enc` are
not in that table yet. An unknown word is a CMake error that lists the known
ones.

> **Android 7.** DIL's minSdk is 24, AAudio is API 26. Without `opensl` an
> Android 7 phone plays nothing: the elements say so in `errorString`, and
> everything else in the app runs. Add `opensl` if you ship to Android 7.

Writing an element without `AUDIO` is a compile error that names the fix:

```
step1_hello.dil:5:5: error: 'SoundEffect' is an opt-in element: add AUDIO to the app's dil_app() (it gives dilc --module audio)
```

On the command line `dilc --check --module audio file.dil` checks a file the way
the build does.

### Assets live under a `.dil` directory

`ASSETS` packs files into the APK (and next to the exe on a desktop). The path a
screen asks for is the asset's path **relative to the directory of the app's
`.dil` files**, so the sounds go *under* that directory:

```
samples/audioguide/
    CMakeLists.txt
    main.cpp
    src/studio.h, studio.cpp
    ui/tapes.dil  pads_page.dil  ...
    ui/sounds/click.wav  pop.wav  tick.wav  tock.wav  tune.ogg  tune.mp3  tune.flac  tune.wav
```

and `source: "sounds/click.wav"`. A folder beside `ui/` instead is refused at
configure time:

```
dil_add_ui: .../samples/audioguide/sounds/click.wav is not under the directory of
any .dil, so there is no path the app could ask for it by
```

---

## 3. Step 1 — the first sound

The smallest app that makes a sound: one button, one `SoundEffect`.

```cmake
# CMakeLists.txt
cmake_minimum_required(VERSION 3.22)
project(hello_sound VERSION 0.1.0 LANGUAGES CXX C)

include(${CMAKE_CURRENT_SOURCE_DIR}/../../dil/CMakeLists.txt)

dil_app(
    SOURCES main.cpp
    DIL     ${CMAKE_CURRENT_SOURCE_DIR}/ui/hello.dil
    ASSETS  ${CMAKE_CURRENT_SOURCE_DIR}/ui/sounds
    AUDIO)
```

```cpp
// main.cpp
#include "dil/app/dil_app.h"
#include "hello.dil.h"

int dil_main(dil::Application& app)
{
    return app.run<ui::Hello>();
}
```

```dil
// ui/hello.dil
Hello : Item {
    id: app

    SoundEffect {
        id: click
        source: "sounds/click.wav"
    }

    ApplicationWindow {
        anchors.fill: parent

        header: ToolBar {
            Label { stretch: 1; text: dTr("Hello, sound") }
        }

        Item {
            width: fill
            height: fill

            Button {
                anchors.centerIn: parent
                highlighted: true
                text: click.loaded ? dTr("Click") : dTr("Loading…")
                onClicked: { click.play() }
            }
        }
    }
}
```

What happens:

1. When `source` is set, `SoundEffect` decodes the file **once**, on a worker
   thread, into memory. `loaded` turns true (and `status` goes from
   `SoundEffect.Loading` to `SoundEffect.Ready`).
2. `play()` hands a new voice to the mixer. The first `play()` of the app opens
   the shared output stream; later ones find it open.
3. A `play()` before the decode finished is not lost: it plays as soon as the
   sound is ready.
4. Five seconds after the last voice ends the mixer closes the stream again
   (the device can sleep). The next `play()` reopens it. That reopening is
   the only latency a `SoundEffect` has — [step 8](#11-step-8--latency-buffers-and-the-shared-stream)
   shows how to keep the stream open.

`SoundEffect` is the right element for anything short and repeated: clicks,
pops, notification blips, game sounds. Each `play()` is a voice of its own, so
presses in quick succession **overlap** instead of restarting each other.

---

## 4. Step 2 — a soundboard

A screen of pads, each playing its own sound. Two DIL habits come in here:
**a reusable component** in a file of its own, and a **`Repeater`** over a list.

### The pad

```dil
// ui/pad.dil
// One pad of the soundboard: a big square that plays its sound when pressed.
// The SoundEffect lives inside the pad, so each pad decodes its sound once,
// when it is made, and every press after that is instant.

Pad : Rectangle {
    id: pad

    property string label: ""
    property string sound: ""          // an asset: "sounds/click.wav"
    property real   volume: 1.0
    property bool   muted: false

    callback played()

    width: 96
    height: 96
    radius: 16
    color: tap.pressed ? Theme.primary : Theme.primaryContainer

    SoundEffect {
        id: fx
        source: pad.sound
        volume: pad.volume
        muted: pad.muted
    }

    Text {
        anchors.centerIn: parent
        text: fx.loaded ? pad.label : "…"
        color: tap.pressed ? Theme.onPrimary : Theme.onPrimaryContainer
        pixelSize: 18
    }

    TapHandler {
        id: tap
        // On the press, not the release: a pad is an instrument.
        onPressedChanged: {
            if pressed {
                fx.play()
                pad.played()
            }
        }
    }
}
```

Things to notice:

- The component's **interface** is its properties (`label`, `sound`, `volume`,
  `muted`) and its **callback** (`played`). The `SoundEffect` inside is private:
  nobody outside the pad knows how it makes its sound.
- `volume` and `muted` are plain bindings onto the effect. Changing the master
  volume slider later moves every pad's `volume`, and through it every
  effect's — no code.
- Playing on **press** (`TapHandler.pressed`) rather than `onClicked` (which
  fires on release) removes 50–150 ms of perceived latency. For a button that
  confirms something, `onClicked` is right; for an instrument, the press.

### The page

```dil
// ui/pads_page.dil
import "pad.dil"

PadsPage : VerticalLayout {
    id: page

    property int presses: 0

    width: fill
    height: content
    padding: 16
    spacing: 12

    Flow {
        width: fill
        spacing: 12

        Repeater {
            model: ["click", "pop", "tick", "tock"]
            delegate: Pad {
                label: modelData
                sound: "sounds/" + modelData + ".wav"
                volume: master.value
                muted: mute.checked
                onPlayed: { page.presses = page.presses + 1 }
            }
        }
    }

    HorizontalLayout {
        width: fill
        height: content
        spacing: 8
        Label { text: dTr("Volume") }
        Slider { id: master; stretch: 1; from: 0; to: 1; value: 0.8 }
        Switch { id: mute; text: dTr("Mute") }
    }

    Label { text: dTr("%1 presses").arg(page.presses) }
}
```

- `Flow` wraps the pads onto as many rows as the width needs; the
  `VerticalLayout` stacks the flow, the volume row and the counter.
- `dTr("%1 presses").arg(...)`, not `dTr("{page.presses} presses")`: a
  translated string with `{ }` holes cannot be looked up in a catalog, and dilc
  warns about it.
- A list literal is a fine model for a fixed set. For sounds the user adds,
  the list would come from C++ as a model — that is what step 6 does for memos.

### SoundEffect's options

| property | meaning |
| --- | --- |
| `source` | asset or path (section 6); setting it decodes the sound |
| `volume` | 0..1, linear; applies to voices playing now and to the next ones |
| `muted` | volume 0 without forgetting the volume |
| `loops` | how many times each `play()` plays it: 1 (default), N, or `SoundEffect.Infinite` (**-2**) until `stop()` |
| `playing` (read-only) | any voice of this effect is sounding |
| `status` (read-only) | `SoundEffect.Null`, `Loading`, `Ready`, `Error` |
| `loaded`, `isLoaded()` | `status == Ready` |
| `errorString` | why `status` is `Error` |
| `play()`, `stop()` | `stop()` ends **every** voice the effect started |
| signals | `playingChanged`, `statusChanged`, `loadedChanged` |

> `SoundEffect.Infinite` is **-2** but `Audio.Infinite` is **-1** — each copies
> its usual counterpart. Write the name, never the number.

A `SoundEffect` keeps the whole decoded sound in memory as float PCM: a second
of stereo 48 kHz is 384 KB. That is nothing for a click and a lot for a song.
Long sounds belong to `Audio`, which streams.

---

## 5. Step 3 — music

`Audio` plays a file or an asset **streamed**: a decoder thread reads a little
ahead of the speaker, so a 60-minute file costs the same memory as a
10-second one.

### First cut

```dil
MusicV1 : VerticalLayout {
    width: fill
    height: content
    padding: 16
    spacing: 12

    Audio {
        id: music
        source: "sounds/tune.ogg"
    }

    Button {
        text: music.playing ? dTr("Pause") : dTr("Play")
        onClicked: { music.toggle() }
    }

    Slider {
        width: fill
        from: 0
        to: music.duration > 0 ? music.duration : 1
        value: music.position
        onMoved: { music.seek(value) }
    }

    Label { text: Math.floor(music.position / 1000) + " / " + Math.floor(music.duration / 1000) + " s" }
}
```

That is a working player. The pieces:

- **`position` and `duration` are milliseconds.** `duration` is 0 until the
  file has been opened (loading starts as soon as `source` is set, so it is
  normally known before the first `play()`); hence `to: music.duration > 0 ? ... : 1`.
- **`position` ticks while playing.** The element raises `positionChanged`
  every `notifyInterval` ms (50 by default, 10 at least), and only while
  something plays: a paused player costs no frames. A slow progress bar can
  set `notifyInterval: 250`.
- **`onMoved`, not `onValueChanged`.** `value` follows `music.position` through
  the binding; `moved` fires only when the *user* drags. Seeking from
  `onValueChanged` would seek on every tick.

### The finished page

The Music page of Tapes adds a format chooser, ±10 s, a loop switch, volume,
a status line — and the audio-focus handling of [step 4](#7-step-4--audio-focus-and-interruptions):

```dil
// ui/music_page.dil (the parts that are about playing)
MusicPage : VerticalLayout {
    id: page

    property string format: "ogg"
    property real   volume: 0.8

    // "1:05" for a number of milliseconds.
    function clock(ms: int) -> string {
        let s = Math.floor(ms / 1000)
        let r = s % 60
        return Math.floor(s / 60) + ":" + (r < 10 ? "0" : "") + r
    }

    Audio {
        id: music
        source: "sounds/tune." + page.format
        volume: page.volume
        loops: loop.checked ? Audio.Infinite : 1
        onErrorOccurred: { Toast.show(dTr("Can't play: %1").arg(message)) }
    }

    Flow {
        width: fill
        spacing: 8
        Repeater {
            model: ["ogg", "mp3", "flac", "wav"]
            delegate: Button {
                text: modelData.toUpperCase()
                checkable: true
                checked: page.format == modelData
                onClicked: { page.format = modelData }
            }
        }
    }

    Label {
        text: music.status == Audio.Loading ? dTr("Loading…")
            : music.status == Audio.Invalid ? music.errorString
            : page.clock(music.position) + " / " + page.clock(music.duration)
    }

    Slider {
        width: fill
        from: 0
        to: music.duration > 0 ? music.duration : 1
        value: music.position
        enabled: music.seekable
        onMoved: { music.seek(value) }
    }

    HorizontalLayout {
        width: fill
        height: content
        spacing: 8
        Button {
            text: music.playing ? dTr("Pause") : dTr("Play")
            highlighted: true
            onClicked: { music.toggle() }
        }
        Button { text: dTr("Stop"); onClicked: { music.stop() } }
        Button { text: dTr("−10 s"); onClicked: { music.seek(Math.max(0, music.position - 10000)) } }
        Button { text: dTr("+10 s"); onClicked: { music.seek(music.position + 10000) } }
    }

    HorizontalLayout {
        width: fill
        height: content
        spacing: 8
        Label { text: dTr("Volume") }
        Slider { stretch: 1; from: 0; to: 1; value: page.volume; onMoved: { page.volume = value } }
        CheckBox { id: loop; text: dTr("Loop") }
    }
}
```

- **Changing `source` stops what was playing** and loads the new file — which
  is why picking another format is one assignment.
- The **status line** reads three things in one binding; it is recomputed only
  when one of them changes.
- `volume` lives on the page (`page.volume`), not on the slider, because step 4
  will compute the player's real volume from it.

### Audio's options

| | |
| --- | --- |
| `source` | what to play (section 6) |
| `autoPlay` | start as soon as it has loaded — what a page that just shows a player wants |
| `volume`, `muted` | 0..1 linear; `muted` keeps the volume |
| `loops` | 1 (default), N, or `Audio.Infinite` (**-1**) |
| `audioFocus` | ask for Android's audio focus on `play()` (default true) — section 7 |
| `notifyInterval` | ms between `positionChanged` while playing (50; 10 minimum) |
| `playing`, `paused` | read-only state |
| `position`, `duration` | ms, read-only |
| `status` | `Audio.NoMedia`, `Loading`, `Loaded`, `EndOfMedia`, `Invalid`; `EndOfMedia` once it has played to the end, until the next `play()`, `seek()`, `stop()` or `source` (`MediaPlayer.mediaStatus` likewise) |
| `seekable` | the length is known (`duration > 0`) |
| `errorString` | the last error |
| `play()`, `pause()`, `stop()` (and back to 0), `toggle()`, `seek(ms)` | |
| signals | `playingChanged(playing)`, `positionChanged(position)`, `durationChanged(duration)`, `statusChanged(status)`, `finished()` (once, after the last loop), `errorOccurred(message)`, `focusLost(transient, canDuck)`, `focusGained()` |

Two `Audio` elements play together (each is its own voice on the mixer). One
`Audio` is one sound at a time.

### `MediaPlayer`

`MediaPlayer` is the same player under the longer names and numbers, so a converted
screen keeps working; the converter writes it. New code should use `Audio`.

```dil
MediaPlayer {
    id: player
    source: "sounds/tune.mp3"
    volume: 0.5                       // also: audioOutput: AudioOutput { volume: 0.5 }
    onPlaybackStateChanged: { console.log("state " + player.playbackState) }
    onErrorOccurred: { console.log(errorString) }
}
Slider {
    width: fill
    to: player.duration
    value: player.position
    onMoved: { player.setPosition(value) }
}
```

| Long form | DIL `MediaPlayer` | DIL `Audio` |
| --- | --- | --- |
| `audioOutput: AudioOutput { volume; muted }` | `volume`, `muted` on the player (the converter folds them) | `volume`, `muted` |
| `playbackState` (`StoppedState`, `PlayingState`, `PausedState`) | same | `playing`, `paused` |
| `mediaStatus` (`NoMedia` … `InvalidMedia`) | same 8 values | `status` (5 values) |
| `error`, `errorString`, `errorOccurred(error, errorString)` | same | `errorString`, `errorOccurred(message)` |
| `setPosition(ms)` | same | `seek(ms)` |
| `loops`, `MediaPlayer.Infinite` | same (-1) | `loops`, `Audio.Infinite` (-1) |
| `hasAudio`, `hasVideo`, `seekable` | `hasVideo` is always false | `seekable` |
| `playbackRate`, `metaData`, video output, network URLs | **not supported** | not supported |

---

## 6. Sources and formats

### What a `source` can be

The elements, `Player`, `Clip` and `dil::audio::open_source()` read a source the
same way:

| written | read as |
| --- | --- |
| `"/data/user/0/…/files/memos/a.opus"`, `"C:\\Music\\a.mp3"` | an absolute path: a file |
| `"file:///…"` | a file |
| `"sounds/click.wav"` | an **asset** first (inside the APK, beside the exe on a desktop), then a path relative to the working directory |
| `"assets:/sounds/click.wav"`, `"assets:/…"` | an asset — for ported code |

Network URLs are not sources. Download first (`dil::net`, or a `Request`) into
`cache_dir()` and play the file.

### Formats

What a file *is* comes from its first bytes, not its name: a `.mp3` that is
really a WAV plays as a WAV. A format whose word is not in the build fails with
an error that names the word:

| format | word | notes |
| --- | --- | --- |
| WAV (PCM 8/16/24/32, float) | always | the cheapest to decode; right for short effects |
| MP3 | `mp3` | |
| Ogg Vorbis | `ogg` | a good default for music in an app: small, free |
| FLAC (native, and FLAC in Ogg) | `flac` | lossless |
| Ogg Opus | `opus` | best for speech; also brings the Opus *encoder* |
| AAC / M4A, WMA, ALAC | — | **not available**: no vendored decoder |

`dil::audio::formats()` returns what this build decodes, as a space-separated
string (`"wav mp3 ogg flac opus"`) — handy for an "about" line or for choosing
what to offer in a file picker.

Choosing for an app's own assets:

- **Effects (`SoundEffect`)**: WAV. Decoded once anyway, so compression saves
  only APK bytes, and WAV needs no decoder word at all.
- **Music (`Audio`)**: Ogg Vorbis, or MP3 if the files come from elsewhere.
- **Speech you record**: Opus (step 6) — a minute of 16 kHz mono speech at
  24 kbit/s is about 180 KB, against 1.9 MB of WAV.

---

## 7. Step 4 — audio focus and interruptions

On Android, apps take turns at the speaker through **audio focus**. A music
app that ignores it keeps blaring through a phone call. DIL's rule, decided
deliberately: **`play()` asks for focus, and the app is told every change —
but nothing pauses by itself. The app decides.**

- `play()` on an `Audio`/`MediaPlayer` requests focus (unless `audioFocus:
  false`) and asks the system *not* to duck the app on its own, so the app's
  handler is what decides about volume.
- `focusLost(transient, canDuck)` tells you what kind of loss it is:

  | `transient` | `canDuck` | typical cause | what a music app does |
  | --- | --- | --- | --- |
  | true | true | a navigation prompt, a notification sound | play on, quieter ("duck") |
  | true | false | a phone call, a voice assistant | pause; resume when focus returns |
  | false | false | another music app started | pause and **stay** paused |

- `focusGained()` follows a transient loss when the other app is done.

The finished Music page:

```dil
MusicPage : VerticalLayout {
    id: page

    property string format: "ogg"
    property real   volume: 0.8
    property bool   ducked: false          // quieter while something else talks
    property bool   resumeOnFocus: false   // paused for a transient loss

    Audio {
        id: music
        source: "sounds/tune." + page.format
        volume: page.ducked ? page.volume * 0.25 : page.volume
        loops: loop.checked ? Audio.Infinite : 1

        onErrorOccurred: { Toast.show(dTr("Can't play: %1").arg(message)) }

        onFocusLost: {
            if canDuck {
                page.ducked = true                  // a navigation prompt: play on, quieter
            } else if transient {
                page.resumeOnFocus = music.playing  // a call: pause, and come back after it
                music.pause()
            } else {
                page.resumeOnFocus = false          // another player took over: stay stopped
                music.pause()
            }
        }
        onFocusGained: {
            page.ducked = false
            if page.resumeOnFocus {
                page.resumeOnFocus = false
                music.play()
            }
        }
    }

    // ... the controls of step 3 ...

    Label {
        visible: page.ducked
        text: dTr("Ducked: something else is speaking")
        color: Theme.onSurfaceVariant
    }
}
```

This is the DIL way of handling state in general: **the facts are properties**
(`ducked`, `resumeOnFocus`), the handlers only change facts, and what the user
hears and sees follows by binding (`volume: page.ducked ? ... : ...`,
`visible: page.ducked`). The handler never sets the volume itself, so the user
dragging the volume slider while ducked does the right thing too.

### Which sounds should not ask for focus

Focus is for sound the user is *listening to*. A key click that steals focus
pauses the user's podcast in another app. So:

- `SoundEffect` never asks for focus.
- An `Audio` used for a short UI sound (a "sent" chime) should say
  `audioFocus: false`.
- Recording (`AudioRecorder`) does not ask for playback focus.

### Elsewhere

| platform | focus |
| --- | --- |
| Android | `AudioManager` focus, through a small listener carried inside `libmain.so` — no Java in the app |
| iOS | the `AVAudioSession`'s interruptions (a call, Siri) arrive as the same `focusLost` / `focusGained` |
| Windows, macOS, Linux, the preview | nothing: the request always succeeds and no loss is ever reported |

### An alarm is not media

An alarm clock wants the **alarm** volume, and to sound through Do Not Disturb
as the system allows. That is a property of the stream, not of a voice:
`dil::audio::StreamOptions::usage = Usage::Alarm`, set on the shared mixer
(section 11). An alarm clock switches the mixer to `Alarm` for the
ring and back to `Media` after:

```cpp
dil::audio::StreamOptions o = dil::audio::mixer::options();
o.usage = dil::audio::Usage::Alarm;     // the alarm volume, focus asked for as an alarm
dil::audio::mixer::set_options(o);      // the open stream reopens with it at once
g_voice = dil::audio::mixer::play(tones::make(r.sound), g_gain);
```

---

## 8. Step 5 — recording

`AudioRecorder` (with `AUDIO record`) records the default microphone into a
16-bit PCM WAV.

### First cut

```dil
RecordV1 : VerticalLayout {
    width: fill
    height: content
    padding: 16
    spacing: 12

    AudioRecorder {
        id: rec
        outputLocation: "take.wav"       // relative: under files_dir()
        onErrorOccurred: { Toast.show(errorString) }
    }

    Audio { id: take }

    Button {
        text: rec.recording ? dTr("Stop") : dTr("Record")
        highlighted: true
        onClicked: {
            if rec.recording {
                rec.stop()
            } else {
                take.stop()
                rec.record()
            }
        }
    }

    ProgressBar { width: fill; from: 0; to: 1; value: rec.level }
    Label { text: (rec.duration / 1000).toFixed(1) + " s" }

    Button {
        text: dTr("Play the take")
        enabled: !rec.recording && rec.actualLocation != ""
        onClicked: {
            take.source = ""                 // the same path again: force a reload
            take.source = rec.actualLocation
            take.play()
        }
    }
}
```

### Permissions

You write **nothing** for the permission:

- `AUDIO record` merges `android.permission.RECORD_AUDIO` into the Android
  manifest at build time. Your `AndroidManifest.xml` does not name it.
- `record()` asks for the permission the first time (the system dialog), and
  starts recording if it is granted. If it is refused, `errorOccurred` fires
  with `"the microphone permission was not granted"` and nothing records.
- **iOS and macOS** need a sentence for the prompt. Put it in the app's
  `IosManifest.json` / `MacManifest.json`:

  ```json
  "usage": { "microphone": "The Memos page records voice memos from the microphone." }
  ```

  The iOS build **fails** when the Android manifest uses the microphone and
  this string is missing, because iOS would kill the app on first use.
- Windows has no permission model for desktop apps: the request answers yes at
  once. (If the user turned the microphone off in Windows' privacy settings,
  the stream fails to open and `errorString` says so.)

To show a "grant microphone" hint *before* the user presses record, a binding
can read `Platform.hasPermission("android.permission.RECORD_AUDIO")` — it
recomputes when a request comes back and whenever the app returns to the
foreground — and a handler can call `Platform.requestPermission(...)`:

```dil
Label {
    visible: !Platform.hasPermission("android.permission.RECORD_AUDIO")
    text: dTr("Tapes needs the microphone to record memos.")
}
```

C++ has the same as `dil::has_permission()` (`dil_screen.h`) and, with an
answer, `dil::platform::request_permissions(names, done)`. The preview has no
permission model: everything reads as granted.

### Where the file goes

| `outputLocation` | file |
| --- | --- |
| `"take.wav"` | `files_dir()/take.wav` (the app's private, persistent storage) |
| `"memos/take.wav"` | `files_dir()/memos/take.wav` — **the folder must exist** |
| an absolute path, or `file://…` | exactly there |

`actualLocation` is the absolute path once recording started. A second
`record()` overwrites the same file — copy or move a take you want to keep
(step 6 does).

### Recorder's options

| | |
| --- | --- |
| `outputLocation` | where (above); default `"recording.wav"` |
| `sampleRate` | a *wish* (0: the device's own). The file is written at the rate the device granted |
| `channelCount` | 1 (default) or 2 |
| `recording`, `recorderState` (`AudioRecorder.StoppedState`, `RecordingState`) | read-only |
| `duration` | ms recorded so far |
| `level` | the peak since the last frame, 0..1 — feed it to a `ProgressBar` for a meter |
| `actualLocation`, `errorString` | read-only |
| `record()`, `stop()` | `stop()` returns when the file is complete and closed |
| signals | `recorderStateChanged()`, `durationChanged(duration)`, `errorOccurred(errorString)` |

The microphone is read on the audio thread into a ring, and a writer thread of
the recorder's own writes the WAV, so the audio thread never touches the disk
and a slow card does not drop samples.

---

## 9. Step 6 — the C++ side: keeping, encoding and sharing memos

The first cut records one take that the next one overwrites. A real memo app
keeps every take, small, in a list, and shares them. That is **logic** — files,
encoding, a list — and in DIL logic lives in C++, behind a **global** the
screens read and call. This is the architecture every larger DIL app uses:

```
  screens (.dil)  --- call --->  global Studio's native functions  --->  C++ (src/studio.cpp)
       ^                                                                     |
       |  bind                                                               |  ui::Studio::set_x(...)
       +---------  global Studio's properties  <-----------------------------+
       +---------  model<MemoRow> bind "tapes::memos()"  <---  dil::VecModel<ui::MemoRow>
```

### The global and the row

```dil
// ui/studio.dil
native {
#include "src/studio.h"
}

// One kept voice memo.
struct MemoRow
{
    file: string       // absolute path of the .opus
    name: string       // "Memo 3"
    length: string     // "0:12"
    date: string       // "2026-10-19 14:05"
}

global Studio
{
    // Where AudioRecorder writes the take (a cache file the C++ owns).
    property string recordPath: ""
    // A take being encoded to Opus on the worker.
    property bool   encoding: false
    property int    memoCount: 0

    // The tone generator (Tone page), on the audio thread.
    property bool   toneOn: false

    // Memos.
    function keepTake(wav: string) native { tapes::keep_take(wav); }
    function deleteMemo(file: string) native { tapes::delete_memo(file); }
    function shareMemo(file: string) native { tapes::share_memo(file); }

    // The tone.
    function toneStart(hz: real, gain: real) native { tapes::tone_start(hz, gain); }
    function toneStop() native { tapes::tone_stop(); }
    function toneSet(hz: real, gain: real) native { tapes::tone_set(hz, gain); }
    function setLowLatency(on: bool) native { tapes::set_low_latency(on); }
    function deviceLine() -> string reads() native { return tapes::device_line(); }
}
```

- A **`struct`** becomes a C++ struct (`ui::MemoRow`) the C++ fills.
- A **global** is one static instance: any screen reads `Studio.encoding`; C++
  writes it with `ui::Studio::set_encoding(true)`, and exactly the bindings that
  read it are recomputed.
- **Native functions** are how screens ask C++ for things. Each is one line
  that forwards to a plain C++ function, so the C++ has no DIL in it beyond the
  generated setters.
- `deviceLine()` is marked `reads()`: it reads nothing DIL can see, so a binding
  may call it but will not re-call it by itself — the Tone page polls it with a
  `Timer` (step 7).

### The C++ header

```cpp
// src/studio.h
#pragma once

#include "studio.dil.h"            // ui::MemoRow, ui::Studio

#include "dil/runtime/dil_model.h"

#include <string>

namespace tapes {

// Sets the globals up and reads the memo folder; harmless to call again.
void ensure();

dil::Model<ui::MemoRow>* memos();

void keep_take(const std::string& wav);
void delete_memo(const std::string& file);
void share_memo(const std::string& file);   // as MP3, through the share sheet

void tone_start(double hz, double gain);
void tone_stop();
void tone_set(double hz, double gain);
void set_low_latency(bool on);
std::string device_line();

} // namespace tapes
```

`main.cpp` calls `tapes::ensure()` before the first frame, so the list is there
when the page shows:

```cpp
int dil_main(dil::Application& app)
{
    tapes::ensure();
    return app.run<ui::Tapes>();
}
```

### The memo list: a model filled off the frame thread

```cpp
// src/studio.cpp (the list)
dil::VecModel<ui::MemoRow> g_memos;
dil::SerialWorker          g_worker;   // encoding, off the frame thread

// Reads the folder on the worker (lengths mean decoding), then hands the rows
// to the frame thread, the only one that may touch a model or a global.
void refresh()
{
    g_worker.post([] {
        std::vector<fs::path> files;
        std::error_code       ec;
        for (fs::directory_iterator it(fs_path(memo_dir()), ec), end; !ec && it != end; it.increment(ec))
            if (it->path().extension() == ".opus")
                files.push_back(it->path());
        std::sort(files.begin(), files.end());   // by name, which is by date
        std::vector<ui::MemoRow> rows;
        for (size_t i = 0; i < files.size(); ++i)
            rows.push_back(row_for(files[i], (int)i + 1));
        std::reverse(rows.begin(), rows.end());   // newest first
        dil::post([rows = std::move(rows)]() mutable {
            g_memos.assign(std::move(rows));
            ui::Studio::set_memoCount(g_memos.count());
        });
    });
}

void ensure()
{
    static bool done = false;
    if (done)
        return;
    done = true;
    std::error_code ec;
    fs::create_directories(fs_path(memo_dir()), ec);
    ui::Studio::set_recordPath(dil::platform::cache_dir() + "/take.wav");
    refresh();
}

dil::Model<ui::MemoRow>* memos()
{
    ensure();   // the preview reaches the C++ through this first
    return &g_memos;
}
```

The pattern to copy: **work on a worker, results through `dil::post`**.
`dil::SerialWorker` (`dil/runtime/dil_worker.h`) is one thread with a queue;
`dil::post` (`dil/runtime/dil_after.h`) runs a lambda on the frame thread at
the top of the next frame. Never write a model or a global from a worker.

A memo's length comes from decoding it — Opus files do not reliably say their
length in the header — which is exactly why the folder is read on the worker:

```cpp
int64_t length_ms(const std::string& file)
{
    std::string error;
    auto src = dil::audio::open_source(file, error);
    if (!src)
        return 0;
    auto dec = dil::audio::open_decoder(std::move(src), error);
    if (!dec || dec->sample_rate() <= 0)
        return 0;
    if (dec->length() > 0)
        return (int64_t)(dec->length() * 1000 / (uint64_t)dec->sample_rate());
    std::vector<float> buf(4096 * (size_t)dec->channels());
    uint64_t frames = 0;
    for (int n; (n = dec->read(buf.data(), 4096)) > 0;)
        frames += (uint64_t)n;
    return (int64_t)(frames * 1000 / (uint64_t)dec->sample_rate());
}
```

### Keeping a take as Opus

```cpp
void keep_take(const std::string& wav)
{
    if (wav.empty())
        return;
    // Its own name, so the next take cannot write over it while it encodes.
    const std::string mine = dil::platform::cache_dir() + "/encoding.wav";
    std::error_code   ec;
    fs::rename(fs_path(wav), fs_path(mine), ec);
    if (ec)
        return;
    ui::Studio::set_encoding(true);
    const std::string out = new_memo_path();      // files_dir()/memos/memo-20261019-140512.opus
    g_worker.post([mine, out] {
        // Off the frame thread: decode the WAV, encode it as Opus, write it.
        std::string        error, ogg;
        std::vector<float> pcm;
        int                rate = 0, channels = 0;
        auto               src  = dil::audio::open_source(mine, error);
        bool ok = src && dil::audio::decode_all(std::move(src), pcm, rate, channels, error) && !pcm.empty();
        if (ok)
        {
            dil::audio::OpusOptions o;   // 16 kHz mono, 24 kbit/s: speech
            ok = dil::audio::encode_opus(pcm.data(), pcm.size() / (size_t)channels, rate, channels, o, ogg,
                                         error) &&
                 write_bytes(out, ogg);
        }
        std::error_code e;
        fs::remove(fs_path(mine), e);
        // Back to the frame thread for everything the screens see.
        dil::post([ok, error] {
            ui::Studio::set_encoding(false);
            if (!ok)
                dil::toast::show("Couldn't keep the memo: " + (error.empty() ? std::string("nothing recorded") : error));
            refresh();
        });
    });
}
```

`encode_opus` and `encode_mp3` take interleaved float PCM at any rate and any
channel count; each resamples (the mixer's windowed-sinc resampler) and mixes
to what its options ask for:

| `OpusOptions` | default | |
| --- | --- | --- |
| `bitrate` | 24000 | bits per second |
| `channels` | 1 | 1 or 2, what the file holds |
| `coding_rate` | 16000 | 8000, 12000, 16000, 24000 or 48000 — the input is resampled to it; 16000 is wideband speech, 48000 full-band music |
| `voice` | true | `OPUS_APPLICATION_VOIP`; false for music (`_AUDIO`) |
| `complexity` | 10 | 0..10 |

| `Mp3Options` | default | |
| --- | --- | --- |
| `bitrate_kbps` | 32 | as MPEG allows for the rate; 32 is good speech at 16 kHz, 128–192 for music at 44.1 |
| `channels` | 1 | 1 or 2 |
| `sample_rate` | 16000 | an MPEG rate, 8000..48000 (16000/22050/24000 are MPEG-2) |

Both run on any thread and never touch the audio device. `decode_all(reader,
pcm, rate, channels, error)` is the matching whole-file decoder, and
`convert(pcm, frames, in_rate, channels, out_rate, out_channels)` resamples and
remixes a buffer.

### Sharing as MP3

Opus is small, but not every app on the other end of a share plays it; MP3
plays everywhere. Shared files must be under `files_dir()`, and on Android the
app needs `FILE_PROVIDER` (in `dil_app()`, plus the `<provider>` in the
manifest — see `samples/audioguide/AndroidManifest.xml`):

```cpp
void share_memo(const std::string& file)
{
    g_worker.post([file] {
        std::string        error, mp3;
        std::vector<float> pcm;
        int                rate = 0, channels = 0;
        auto               src  = dil::audio::open_source(file, error);
        bool ok = src && dil::audio::decode_all(std::move(src), pcm, rate, channels, error) &&
                  dil::audio::encode_mp3(pcm.data(), pcm.size() / (size_t)channels, rate, channels,
                                         dil::audio::Mp3Options{}, mp3, error);
        const std::string rel = "share/" + fs_path(file).stem().u8string() + ".mp3";
        ok = ok && write_bytes(dil::platform::files_dir() + "/" + rel, mp3);
        dil::post([ok, rel, error] {
            if (!ok || !dil::platform::share_file(rel, "audio/mpeg"))
                dil::toast::show(error.empty() ? std::string("Couldn't share the memo") : error);
        });
    });
}
```

`share_file` opens the chooser on Android, the share UI on Windows; it takes a
path **relative to** `files_dir()`. `share_files` shares several, with text.

### The Memos page

```dil
// ui/memos_page.dil
import "studio.dil"

native {
#include "src/studio.h"
}

MemosPage : VerticalLayout {
    id: page

    property model<MemoRow> memos bind "tapes::memos()"
    property string playing: ""         // the file the player has

    function toggleRecording() {
        if recorder.recording {
            recorder.stop()
            Studio.keepTake(recorder.actualLocation)
        } else {
            player.stop()
            recorder.record()           // asks for the microphone the first time
        }
    }

    function togglePlay(file: string) {
        if page.playing == file {
            player.toggle()
        } else {
            page.playing = file
            player.source = file
            player.play()               // plays as soon as it has loaded
        }
    }

    function clock(ms: int) -> string {
        let s = Math.floor(ms / 1000)
        let r = s % 60
        return Math.floor(s / 60) + ":" + (r < 10 ? "0" : "") + r
    }

    width: fill
    height: fill
    padding: 16
    spacing: 12

    AudioRecorder {
        id: recorder
        outputLocation: Studio.recordPath
        channelCount: 1
        sampleRate: 16000               // speech; what the Opus encoder keeps anyway
        onErrorOccurred: { Toast.show(dTr("Can't record: %1").arg(errorString)) }
    }

    Audio {
        id: player
        onFinished: { page.playing = "" }
        onErrorOccurred: { Toast.show(dTr("Can't play the memo: %1").arg(message)) }
    }

    // The record button and the level meter.
    HorizontalLayout {
        width: fill
        height: content
        spacing: 12
        RoundButton {
            text: recorder.recording ? "■" : "●"
            highlighted: true
            enabled: !Studio.encoding
            onClicked: { page.toggleRecording() }
        }
        VerticalLayout {
            stretch: 1
            height: content
            spacing: 4
            Label {
                text: recorder.recording ? dTr("Recording %1").arg(page.clock(recorder.duration))
                    : Studio.encoding ? dTr("Keeping the memo…")
                    : dTr("%1 memos").arg(Studio.memoCount)
            }
            ProgressBar { width: fill; from: 0; to: 1; value: recorder.level }
        }
        BusyIndicator { visible: Studio.encoding; running: Studio.encoding; width: 24; height: 24 }
    }

    ListView {
        width: fill
        stretch: 1
        model: page.memos
        delegate: HorizontalLayout {
            width: fill
            height: 56
            spacing: 4
            ToolButton {
                text: page.playing == model.file && player.playing ? "❚❚" : "▶"
                onClicked: { page.togglePlay(model.file) }
            }
            VerticalLayout {
                stretch: 1
                height: content
                Label { text: model.name }
                Label {
                    text: page.playing == model.file && player.duration > 0
                          ? page.clock(player.position) + " / " + model.length
                          : model.length + "  ·  " + model.date
                    color: Theme.onSurfaceVariant
                    fontSize: Theme.smallFontSize
                }
            }
            ToolButton { text: dTr("Share"); onClicked: { Studio.shareMemo(model.file) } }
            ToolButton {
                text: dTr("Delete")
                onClicked: {
                    if page.playing == model.file {
                        player.stop()
                        page.playing = ""
                    }
                    Studio.deleteMemo(model.file)
                }
            }
        }
    }
}
```

What the page owns and what C++ owns:

- **The page owns the devices**: the `AudioRecorder` and the `Audio` are
  elements, so they stop when the page goes. That is also why the page, not
  C++, decides "stop the player before recording".
- **C++ owns the data**: where the take goes (`Studio.recordPath`), the list,
  the encoding, the files. The page never builds a path.
- **One player for the whole list.** Each row compares its file with
  `page.playing` to show ▶ or ❚❚ and its own position. Twenty `Audio`
  elements, one per row, would each open a decoder.
- `property model<MemoRow> memos bind "tapes::memos()"` hands the C++ model to
  the page. The preview's build compiles `src/studio.cpp` too
  (`PREVIEW_HARNESS` in `CMakeLists.txt`), so the preview shows real memos.

---

## 10. Step 7 — making sound in C++: voices on the mixer

Not every sound is a file. A tone, a metronome, an alarm that swells, a
synthesizer: these are **computed**, sample by sample, on the audio thread.
The easy way in is a `dil::audio::Voice` on the shared mixer — it mixes with
every element and you get resampling, gain ramps and clean stops for free.

### A voice

```cpp
// A sine with a soft edge. The frame thread writes the targets (atomics: no
// lock may be taken on the audio thread); pull() glides towards them, so a
// slider dragged never clicks.
class ToneVoice final : public dil::audio::Voice
{
public:
    std::atomic<float> hz{440.0f};
    std::atomic<float> gain{0.2f};

    int sample_rate() const override { return kRate; }
    int channels() const override { return 1; }

    int pull(float* out, int frames) override
    {
        const float want_hz   = hz.load(std::memory_order_relaxed);
        const float want_gain = gain.load(std::memory_order_relaxed);
        for (int i = 0; i < frames; ++i)
        {
            hz_   += (want_hz - hz_) * 0.001f;     // ~20 ms glide at 48 kHz
            gain_ += (want_gain - gain_) * 0.001f;
            phase_ += 2.0 * 3.14159265358979 * hz_ / kRate;
            if (phase_ > 2.0 * 3.14159265358979)
                phase_ -= 2.0 * 3.14159265358979;
            out[i] = gain_ * (float)std::sin(phase_);
        }
        return frames;   // never ends by itself: stop() ends it
    }

private:
    static constexpr int kRate = 48000;   // the mixer resamples to the device's
    double phase_ = 0;
    float  hz_    = 440.0f;
    float  gain_  = 0.0f;                 // fades in from silence
};
```

The contract of `pull(out, frames)`:

- It runs **on the audio thread**. No mutex, no `new`/`malloc` (that includes
  `std::string`, `std::vector::push_back`, `std::function` creation), no file
  or log I/O. Read parameters from atomics.
- Write up to `frames` interleaved frames at **your** rate and channel count —
  the mixer converts. Return how many you wrote; **fewer than asked means the
  voice has ended** (a one-shot beep). A voice with nothing *yet* writes
  silence and returns `frames`.

### Starting, changing, stopping it

```cpp
std::shared_ptr<ToneVoice> g_tone;
dil::audio::VoiceId        g_tone_id = 0;

void tone_start(double hz, double gain)
{
    if (g_tone_id && dil::audio::mixer::active(g_tone_id))
        return tone_set(hz, gain);
    g_tone = std::make_shared<ToneVoice>();
    tone_set(hz, gain);
    g_tone_id = dil::audio::mixer::play(g_tone, 1.0f, [] {
        // On the frame thread, once the voice is gone (stopped, or the
        // output could not keep it).
        g_tone_id = 0;
        ui::Studio::set_toneOn(false);
    });
    ui::Studio::set_toneOn(g_tone_id != 0);
    if (!g_tone_id)
        dil::toast::show("No audio output: " + dil::audio::mixer::error());
}

void tone_stop()
{
    if (g_tone_id)
        dil::audio::mixer::stop(g_tone_id);   // fades out over a few ms
}

void tone_set(double hz, double gain)
{
    if (!g_tone)
        return;
    g_tone->hz.store((float)hz, std::memory_order_relaxed);
    g_tone->gain.store((float)gain, std::memory_order_relaxed);
}
```

- `mixer::play(voice, gain, on_end)` returns a `VoiceId`, or 0 if no output
  could be opened (`mixer::error()` says why). `on_end` runs on the frame
  thread, once, however the voice ended.
- `mixer::set_gain(id, g)`, `set_paused(id, on)` and `stop(id)` **ramp** over a
  buffer or a few milliseconds, so none of them click.
- `Studio.toneOn` is set from `on_end`, so the button shows the truth even if
  the voice ended for a reason the screen did not cause.

### The Tone page

```dil
// ui/tone_page.dil
import "studio.dil"

TonePage : VerticalLayout {
    id: page

    property string device: ""

    width: fill
    height: content
    padding: 16
    spacing: 12

    // Granted numbers are not reactive (they live in C++): look again twice a
    // second while the page is up.
    Timer {
        interval: 500
        running: true
        repeat: true
        triggeredOnStart: true
        onTriggered: { page.device = Studio.deviceLine() }
    }

    HorizontalLayout {
        width: fill
        height: content
        spacing: 8
        Button {
            text: Studio.toneOn ? dTr("Stop") : dTr("Start")
            highlighted: true
            onClicked: {
                if Studio.toneOn {
                    Studio.toneStop()
                } else {
                    Studio.toneStart(pitch.value, level.value)
                }
            }
        }
        Label { text: Math.round(pitch.value) + " Hz" }
    }

    Label { text: dTr("Pitch") }
    Slider {
        id: pitch
        width: fill
        from: 110
        to: 1760
        value: 440
        onMoved: { Studio.toneSet(pitch.value, level.value) }
    }

    Label { text: dTr("Level") }
    Slider {
        id: level
        width: fill
        from: 0
        to: 0.5
        value: 0.2
        onMoved: { Studio.toneSet(pitch.value, level.value) }
    }

    Switch {
        text: dTr("Low latency")
        onToggled: { Studio.setLowLatency(checked) }
    }

    Text {
        width: fill
        wrapMode: Text.Wrap
        color: Theme.onSurfaceVariant
        pixelSize: Theme.smallFontSize
        text: page.device
    }
}
```

### Why on the audio thread?

A `Timer` firing `click.play()` 120 times a minute drifts and jitters with the
frame rate: a frame is ~16 ms, and the sound starts at the next mixer buffer
after that. A voice that counts samples is exact to the sample. That is what
`samples/audio`'s metronome (`samples/audio/audio_app.h`) does — a click every
`60 * rate / bpm` samples, accented on the bar — and what an app's tones do.

### Gain from the frame thread

The voice glides its own gain above; a slower change is easier from the frame
thread with `set_gain`, which ramps between calls. An alarm's crescendo raises
the ring from 5 % to full over N seconds,
perceptually (square of the progress), five times a second:

```cpp
g_ramp = dil::every(kRampStep, [] {
    g_ramp_elapsed += kRampStep;
    const float p = std::min(1.0f, (float)g_ramp_elapsed / (float)g_ramp_ms);
    g_gain = 0.05f + (g_target - 0.05f) * p * p;
    if (g_voice)
        dil::audio::mixer::set_gain(g_voice, g_gain);
    if (p >= 1.0f)
        g_ramp.cancel();
});
```

---

## 11. Step 8 — latency, buffers and the shared stream

### What "latency" means here

From `play()` (or a sample written in `pull()`) to sound in the air:

1. **Opening the stream**, if it is closed: tens of milliseconds, more on some
   Bluetooth outputs. Avoided by keeping it open.
2. **Waiting for the next buffer**: up to one callback period.
3. **The device's own buffering**: the rest of `Granted::latency_ms`.

### The latency classes

| `Latency` | for | what you get |
| --- | --- | --- |
| `Normal` (default) | music, UI sounds | the platform's default buffer |
| `Low` | an instrument, a metronome, a game | as small as the device goes. Measured: Android 14 (AAudio) 48 kHz, 192-frame bursts, **8 ms** output latency, no underruns; Windows WASAPI 480-frame period (10 ms), 22 ms of buffer — that machine's driver floor (`IAudioClient3` is used to reach the engine's smallest period) |
| `PowerSaving` | long playback with the screen off (audiobooks) | larger buffers, fewer wake-ups |

The shared mixer takes its class from `mixer::set_options()`; an **open stream
reopens at once** with the new one, voices and all. Tapes' switch:

```cpp
void set_low_latency(bool on)
{
    dil::audio::StreamOptions o = dil::audio::mixer::options();
    o.latency = on ? dil::audio::Latency::Low : dil::audio::Latency::Normal;
    dil::audio::mixer::set_options(o);   // an open stream reopens at once; voices carry on
}
```

Low latency costs battery: smaller buffers wake the CPU more often. Switch it
on for the page that needs it, not for the app.

### What the device granted

Everything you ask for is a wish. Read what you got:

```cpp
std::string device_line()
{
    const dil::audio::Granted g = dil::audio::mixer::granted();
    if (g.sample_rate == 0)
    {
        const std::string e = dil::audio::mixer::error();
        return e.empty() ? std::string("output closed (it opens with the next sound)") : "no output: " + e;
    }
    char buf[200];
    snprintf(buf, sizeof buf, "%d Hz, %d ch, %d frames a callback, %.1f ms latency, %llu underruns",
             g.sample_rate, g.channels, g.buffer_frames, g.latency_ms,
             (unsigned long long)dil::audio::mixer::underruns());
    return buf;
}
```

- `buffer_frames` is frames per callback (WASAPI's period, AAudio's burst).
- `latency_ms` is the backend's estimate, write to speaker.
- `underruns` counts callbacks that were late, so the device played silence.
  It should stay 0; if it climbs, a `pull()` is doing too much (or allocating).
- All zeros means the stream is closed — the mixer closes it when idle.

### Keeping the stream open

```cpp
dil::audio::mixer::set_keep_open(true);      // from the first voice on, never close
dil::audio::mixer::set_idle_close_ms(10000); // or: close after 10 s idle (default 5000)
dil::audio::mixer::set_master_gain(0.5f);    // over every voice (ramped)
```

`set_keep_open(true)` gives the lowest first-sound latency (a game, a drum
pad), at the cost of the audio device staying awake. Most apps should leave
the default.

---

## 12. Raw streams: `Out` and `In`

Sometimes the mixer is in the way: a synthesizer engine that wants the device
to itself, at its own rate, or code ported from another audio library that
expects a callback. Open your own stream.

### `Out`: a synthesizer

```cpp
struct Synth
{
    std::atomic<float> hz{220.0f};
    std::atomic<bool>  gate{false};
    double phase = 0;
    float  env   = 0;

    // Audio thread: no locks, no allocation, no I/O.
    void render(float* out, int frames, int channels)
    {
        const double rate  = dil::audio::callback_rate();
        const double step  = 2 * 3.14159265358979 * hz.load(std::memory_order_relaxed) / rate;
        const float  goal  = gate.load(std::memory_order_relaxed) ? 0.3f : 0.0f;
        for (int i = 0; i < frames; ++i)
        {
            env += (goal - env) * 0.002f;          // a short attack and release
            phase += step;
            const float s = env * (float)std::sin(phase);
            for (int c = 0; c < channels; ++c)
                out[i * channels + c] = s;
        }
        if (phase > 1e6)
            phase = std::fmod(phase, 2 * 3.14159265358979);
    }
};

Synth           g_synth;
dil::audio::Out g_out;

bool synth_start()
{
    dil::audio::StreamOptions o;
    o.latency  = dil::audio::Latency::Low;   // an instrument
    o.channels = 2;
    g_out = dil::audio::Out::open(o, [](float* out, int frames, int channels) {
        g_synth.render(out, frames, channels);
    });
    if (!g_out.valid())
        return false;                         // g_out.error() says why
    return true;
}

void synth_note(float hz, bool down)          // frame thread: a key pressed
{
    g_synth.hz.store(hz, std::memory_order_relaxed);
    g_synth.gate.store(down, std::memory_order_relaxed);
}
```

Rules of the callback:

- **Write every sample.** The buffer holds garbage when you are called.
- Samples are float, interleaved, in [-1, 1].
- `dil::audio::callback_rate()` is the rate *this* callback runs at. Read it
  inside the callback: it can change.
- **Device changes are followed.** Unplug the headphones and the stream moves
  to the new default device and carries on, perhaps at a new rate;
  `reopened()` counts it, so read `granted()` again when it moves.
- `stop()` silences without closing, `start()` resumes, `close()` (or the last
  handle going away — `Out` is a shared handle) ends it.
- `underruns()` and `frames()` are there for a diagnostics line.

### An engine with a blocking `write()`

Many engines (and other libraries' sinks) are written as "render a block, then
a blocking `write()` paced by the device". That does not fit a callback
directly; put a **ring buffer** between them. The engine's render task calls `sink_write()`, which
fills a ring sized in device bursts (`granted().buffer_frames × 4`, at least
1024 frames) and blocks while it is full; `Out`'s callback drains it with a
`try_lock` (it never waits on the audio thread) and plays silence — counting a
starve — if the engine fell behind. The ring is primed with silence so the
device has the whole ring as runway before the first block arrives.

### Focus for your own stream

An `Out` is not a `Player`: it does not ask for focus. If what it plays is
something the user listens to, ask yourself:

```cpp
int g_focus = 0;

void synth_take_focus()
{
    g_focus = dil::audio::focus::request([](dil::audio::focus::Change c) {
        using C = dil::audio::focus::Change;
        if (c == C::Lost || c == C::LostTransient)
            g_out.stop();                     // silent, still open
        else if (c == C::Gained)
            g_out.start();
        // LostTransientCanDuck: an instrument plays on.
    });
}

void synth_drop_focus()
{
    if (g_focus)
        dil::audio::focus::abandon(g_focus);
    g_focus = 0;
}
```

### `In`: the microphone, live

`In` is `Out`'s twin for capture (with `AUDIO record`). It needs the
microphone permission granted *before* `open()` — use
`dil::platform::request_permissions({"android.permission.RECORD_AUDIO"}, done)`
first. A live level meter that records nothing:

```cpp
std::atomic<float> g_peak{0};
dil::audio::In     g_in;

void meter_start()
{
    g_in = dil::audio::In::open({}, [](const float* in, int frames, int channels) {
        float peak = 0;
        for (int i = 0; i < frames * channels; ++i)
            peak = std::max(peak, std::fabs(in[i]));
        float cur = g_peak.load(std::memory_order_relaxed);
        while (peak > cur && !g_peak.compare_exchange_weak(cur, peak, std::memory_order_relaxed))
        {
        }
    });
}

// Frame thread, from a Timer or dil::every: the loudest since the last call.
float meter_take() { return g_peak.exchange(0); }
```

There is **no duplex stream**: input and output are two streams on two clocks
of the same hardware. An app that monitors its input (an app's line in) keeps
a capture ring that drops the oldest frames when full, so drift shows as an
occasional short read rather than a growing delay. `In::overruns()` counts
frames dropped because your callback was late.

---

## 13. Player, Clip and Recorder without elements

The elements are thin wrappers. C++ that wants sound with no screen involved
— a service, a game loop, a background task — uses the objects directly. All
of their calls and callbacks are frame-thread.

```cpp
dil::audio::Player   g_player;
dil::audio::Clip     g_click;
dil::audio::Recorder g_rec;

void players()
{
    g_player.on_loaded([] { /* duration_ms() is known */ });
    g_player.on_finished([] { /* the last loop ended */ });
    g_player.on_error([](const std::string& e) { (void)e; });
    g_player.on_focus_lost([](bool transient, bool can_duck) {
        if (!can_duck)
            g_player.pause();
        (void)transient;
    });
    g_player.set_loops(-1);
    g_player.set_volume(0.7f);
    g_player.open("sounds/tune.ogg");     // loading starts now
    g_player.play();

    g_click.load("sounds/click.wav");
    g_click.play(0.8f);                   // a voice of its own each time

    dil::audio::StreamOptions o;
    o.sample_rate = 16000;
    o.channels    = 1;
    g_rec.start("/abs/path/take.wav", o, [](bool ok, const std::string& error) {
        // ok: recording started (the permission was asked for first)
    });
}
```

| element | object | header |
| --- | --- | --- |
| `Audio`, `MediaPlayer` | `dil::audio::Player` (`open`, `play`, `pause`, `stop`, `seek_ms`, `state`, `status`, `position_ms`, `duration_ms`, `set_volume`, `set_muted`, `set_loops`, `set_request_focus`, `on_*`) | `dil_audio.h` |
| `SoundEffect` | `dil::audio::Clip` (`load`, `play(gain, loops)` → `VoiceId`, `stop`, `set_gain`, `status`, `on_status`, `on_stopped`) | `dil_audio.h` |
| `AudioRecorder` | `dil::audio::Recorder` (`start(path, options, done)`, `stop`, `recording`, `duration_ms`, `take_peak`) | `dil_audio.h` |

`Recorder::start` takes an **absolute** path; the relative-to-`files_dir()`
rule is the element's.

Writing a WAV of your own (a generated sound, a mixdown) is
`dil/runtime/dil_wav.h`:

```cpp
bool write_tone_wav(const std::string& path)
{
    const int rate = 48000;
    std::vector<int16_t> s(rate / 2);
    for (size_t i = 0; i < s.size(); ++i)
        s[i] = (int16_t)(8000 * std::sin(2 * 3.14159265358979 * 440.0 * (double)i / rate));
    return dil::write_wav_file(path, s.data(), s.size(), 1, rate, dil::WavSampleFormat::PCM16);
}
```

---

## 14. The app in the background

What happens to sound when the user leaves the app:

- **The audio thread keeps going.** Streams, the mixer and voices are not tied
  to the window: a playing `Audio` keeps playing after the Home button.
- **The frame thread stops while the activity has no window** (Android) — and
  with it every handler, `Timer`, `dil::after`, `dil::post` and every `on_...`
  callback. So a song that ends in the background raises `finished` when the
  app comes back, not when it ends; a playlist that advances in `onFinished`
  stalls after the first track.
- **Android may kill a background process** at any time. DIL has no media
  foreground service and no media session (lock-screen controls, headset
  buttons) — those were deliberately left out of `dil::audio`'s first scope.
  The one foreground service there is belongs to alarms (`dil::alarm`, which
  an app uses to ring).
- **iOS** stops background audio unless the app declares it:
  `"background_modes": ["audio"]` in `IosManifest.json`.

So, for an app of today:

- A **game, a soundboard, an instrument**: pause in `onSuspended` and resume in
  `onActivated` — the root component's lifecycle handlers:

  ```dil
  Tapes : Item {
      onSuspended: { Studio.toneStop() }
  }
  ```

- **A recording in progress**: stop and keep it in `onSuspended` (when its page
  is left, too); the process may never come back to finish it.
- **Music**: it plays on while the process lives. Do not promise more than
  that until DIL has a media session.

---

## 15. Testing audio

Tests should not make noise, and should check the sound that was actually
produced. The mixer has an **offline mode**: while it is on, `play()` opens no
device and you pull frames yourself.

```cpp
class Beep final : public dil::audio::Voice
{
public:
    int sample_rate() const override { return 48000; }
    int channels() const override { return 1; }
    int pull(float* out, int frames) override
    {
        int n = 0;
        for (; n < frames && left_ > 0; ++n, --left_, ++t_)
            out[n] = 0.3f * (float)std::sin(2 * 3.14159265358979 * 880.0 * t_ / 48000.0);
        return n;                                 // fewer than asked: the voice has ended
    }

private:
    int  left_ = 48000 / 10;                      // 100 ms
    long t_    = 0;
};

float offline_peak()
{
    dil::audio::mixer::use_offline(48000, 2);
    dil::audio::mixer::play(std::make_shared<Beep>(), 1.0f);
    std::vector<float> buf(1024 * 2);
    float peak = 0;
    for (int i = 0; i < 10; ++i)
    {
        dil::audio::mixer::render_offline(buf.data(), 1024);
        for (float s : buf)
            peak = std::max(peak, std::fabs(s));
    }
    dil::audio::mixer::use_device();
    return peak;
}
```

The elements can be driven headless the same way: `tests/media-audio/audio_element_dtest.cpp`
puts a screen with `Audio`, `MediaPlayer` and `SoundEffect` under
`dil::test::Screen<T>`, and each test "frame" renders 1024 offline frames and
then takes a screen frame — so `position`, `finished` and `playing` are checked
against audio that was really pulled:

```cpp
void step(Screen<ui::AudioElement>& s)
{
    std::this_thread::sleep_for(std::chrono::milliseconds(2));   // let the decoder thread run
    std::vector<float> buf(1024 * 2);
    audio::mixer::render_offline(buf.data(), 1024);
    s.frame();
}
```

The suites in the repository:

| | |
| --- | --- |
| `tests/media-audio/audio-test.ps1` | decoders against libsndfile references, the resampler, the mixer and Player offline, WASAPI for real (`-Offline` skips the device) |
| `tests/media-audio/audio-element-test.ps1` | the elements, headless, mixer offline |
| `tests/media-audio/size-variants.ps1` | what each keyword costs |
| `samples/audio` | the device check: all four formats, effects, a metronome with the granted numbers, recording |

---

## 16. Platforms

| platform | output and input | focus | state |
| --- | --- | --- | --- |
| Android 8+ | AAudio (dlopen'd) | `AudioManager` audio focus | built, measured on the phone |
| Android 7 | OpenSL ES, only with `AUDIO opensl` | as above | built |
| Windows (and the preview) | WASAPI shared mode, event-driven; `Latency::Low` through `IAudioClient3` | none | built, measured |
| macOS | CoreAudio: the default output unit, a HAL unit for the microphone | none | **first compile and run owed** |
| iOS | CoreAudio RemoteIO, `AVAudioSession` Playback (PlayAndRecord once something records) | session interruptions | **first compile and run owed** |
| Linux | PipeWire, else PulseAudio, else ALSA, each dlopen'd | none | **first compile owed** (the sysroot needs the PipeWire/PulseAudio headers) |

**Not in `dil::audio` (on purpose, for now):** a media session (lock screen,
headset buttons, SMTC, MPRIS), video, effect graphs, spatial audio, MIDI,
network sources, AAC, playback rate.

---

## 17. Troubleshooting

| symptom | likely cause |
| --- | --- |
| dilc: `'Audio' is an opt-in element: add AUDIO...` | `AUDIO` missing from `dil_app()` |
| CMake: `... is not under the directory of any .dil` | the `ASSETS` folder is beside the `.dil` files instead of under their directory (section 2) |
| `errorString`: the format's word is missing | e.g. an `.ogg` in a build without `ogg` |
| no sound at all on an Android 7 phone | AAudio needs API 26: add `opensl` |
| a `SoundEffect`'s first press is late, later ones are not | the shared stream was closed (idle 5 s); `mixer::set_keep_open(true)` |
| clicks or crackle | a `pull()`/callback that allocates, locks or logs; check `underruns()` |
| `positionChanged` stops in the background; `finished` arrives late | the frame thread does not run without a window (section 14) |
| recording fails: `cannot write …` | `outputLocation`'s folder does not exist |
| recording fails: `the microphone permission was not granted` | the user said no; Android will not ask again after two refusals — send them to the app's settings |
| the recorded file has another rate than `sampleRate` | `sampleRate` is a wish; the file is written at the granted rate |
| the user's podcast pauses when the app clicks | an `Audio` used for a UI sound asks for focus: `audioFocus: false`, or use `SoundEffect` |
| the app keeps playing through a call | `onFocusLost` is not handled — nothing pauses by itself |
| `tools\preview.ps1` fails: `CMake can not determine linker language for target: dil_opus` (or `dil_shine`) | fixed on 2026-10-19: the preview's own project enabled C only for `SQL`/AVIF apps, and libopus/shine are C. It now enables C for `AUDIO opus`/`mp3enc` too. A build directory configured before the fix may need `build.ps1` run once more (or the `build\<abi>-<app>\preview` folder deleted) to reconfigure |
| a `.dil` file named `audio.dil` (or another control's name) breaks the build | generated headers are `gen/<stem>.dil.h`; an app file with a control's stem collides. Name it `music.dil` |

---

## 18. Quick reference

```cmake
dil_app(... AUDIO [mp3] [ogg] [flac] [opus] [mp3enc] [record] [opensl])
```

```dil
SoundEffect { id: fx; source: "sounds/click.wav"; volume: 0.8 }        // fx.play()  fx.stop()  fx.loaded
Audio {                                                                  // play pause stop toggle seek(ms)
    id: music; source: "sounds/tune.ogg"; loops: Audio.Infinite; autoPlay: false
    volume: 0.8; muted: false; audioFocus: true; notifyInterval: 50
    onFinished: { }  onErrorOccurred: { message }  onFocusLost: { transient; canDuck }  onFocusGained: { }
}                                                                        // playing paused position duration status seekable
MediaPlayer { source: "a.mp3" }                                         // longer names: playbackState mediaStatus setPosition
AudioRecorder { id: rec; outputLocation: "take.wav"; channelCount: 1 }  // record() stop() recording duration level actualLocation
```

```cpp
#include "dil/audio/dil_audio.h"         // Out In mixer Voice Player Clip Recorder focus open_source open_decoder formats
#include "dil/audio/dil_audio_codec.h"   // encode_opus encode_mp3 decode_all convert
#include "dil/runtime/dil_wav.h"         // write_wav_file, a streaming WAV writer, a reader

auto id = dil::audio::mixer::play(std::make_shared<MyVoice>(), 1.0f, [] { /* ended */ });
dil::audio::mixer::set_gain(id, 0.5f);  dil::audio::mixer::stop(id);
dil::audio::mixer::set_options({0, 2, dil::audio::Latency::Low});
dil::audio::mixer::set_keep_open(true);
auto out = dil::audio::Out::open(options, [](float* f, int frames, int ch) { /* fill all */ });
```

| rule | |
| --- | --- |
| handlers and `on_*` callbacks | frame thread |
| `pull()`, `Out`/`In` callbacks | audio thread: atomics only |
| encoding, decoding whole files, folder scans | a worker (`dil::SerialWorker`), back with `dil::post` |
| `Audio.Infinite` / `SoundEffect.Infinite` | -1 / -2 — use the names |
| a relative recorder path | under `files_dir()`, folder must exist |
| focus | asked by `Audio`/`MediaPlayer`; never acted on for you |
