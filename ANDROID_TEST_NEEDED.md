# Android: tests still needed

Written 2026-12-24, after the renderer/host unification work. Everything below
was changed on Android **without being built or run for Android**: the only
check at the time was the NDK's clang with `-fsyntax-only` on
`dil/app/dil_app_android.cpp`, `dil/render/dil_gl.cpp` and
`dil/render/dil_gpu.cpp`.

**Run on a phone the same day** (see Results at the end; rdil's last three
checks the day after): one device, 60 and 90 Hz, an Adreno GPU, Android 14.
`[x]` passed there, `[ ]` still open, with the reason. What is still open needs
other hardware (a Mali or PowerVR phone, section 7; a phone with neither a
surfaceless context nor a pbuffer, section 1) or a decision (section 2, the
replaced instance's empty window). "Before" is the commit before the refactor (`0b86f0c`), built and
installed the same way.

Delete this file once the open items are done.

## Setup

```sh
./build.sh --local-dil --install samples/gfx        # paths, gradients, mipmaps, layers
./build.sh --local-dil --install samples/effects    # blur, shadow, colour effects
adb logcat -s dilapp dilstart dilframe dil
```

Switches (set, then restart the app unless noted):

```sh
adb shell setprop debug.dil.frames 1     # the frame log, a few lines a second
adb shell setprop debug.dil.pace 1       # one line per frame: how it was paced
adb shell setprop debug.dil.partial 0    # whole frames, to compare
adb shell setprop debug.dil.divisor 0    # a frame for every refresh, to compare
```

Test on at least one 60 Hz and one 90/120 Hz device if possible, and on one
old or low-end device (the EGL fallbacks in section 1 only show there).

The scripts the run below used are in `tools/`: `android-cold-start.sh`,
`android-gfx-pages.ps1` (every part of samples/gfx photographed at fixed scroll
offsets, to compare two builds pixel for pixel), `android-settings-shots.ps1`,
`android-lifecycle-check.ps1`, `android-stale-check.ps1`,
`android-scroll-times.ps1`, beside the older `android-pacing-test.sh` and
`android-rotation-check.sh`.

## 1. Renderer started before the window arrives (new, highest risk)

`AppLoop::prepare_display()` now creates the EGL display, config and context,
starts the renderer and loads the fonts before Android delivers the first
window. `init_display()` then only makes the surface.

- [x] **Cold start works.** The first frame is correct (text present, right
      size, right fonts). Logcat shows
      `the renderer was started before the window came (N ms)` (4 to 8 ms; 50 ms
      the first start after an install) followed by the `dilstart` line.
- [x] **Startup time.** Median of 7 cold starts, "first frame shown N ms after
      the app started": samples/gfx 130.5 before, 120.7 after; samples/effects
      97.7 before, 87.7 after.
- [x] **Fonts and density.** samples/controlsgallery and samples/materialyou at
      the default settings, at font scale 1.3 and at 330 dpi (`wm density`): the
      same pictures as before, pixel for pixel.
- [x] **Bundled fonts.** samples/materialyou (Roboto Flex) shows them in the
      picture taken as `am start -W` returns.
- [x] **Fallback device**, simulated: no such device at hand, so a throwaway
      build answered "no surfaceless context" and made no pbuffer
      (`open_display()`, `park_display()`). The early start then says nothing
      and logs no error, the window's arrival does everything (first frame
      131 ms after the start, the same picture), and each leave logs `the GL
      context cannot be kept without a window; it goes with it` and comes back
      with the right picture: home x5, recents x20, sleep and wake, a rotation
      while behind. **On a real device of that kind: still untested.**
- [x] **Window never comes / comes late.** Started with the screen off, then
      woken: the first frame came at the wake (6.2 s after the start), the same
      picture as an ordinary start, no crash. (No lock screen is set on the
      test phone, so "unlock" was the wake alone.)

## 2. Leaving and returning (parked context)

The parked-context path existed before; the early start now feeds into it, and
`park_display()` reuses an existing 1×1 pbuffer instead of making a second.

- [x] Home, then back to the app, five times: same picture, same process, no
      `the GL context did not outlive the window` in the log.
- [x] Recents and back, 20 times quickly, four rounds. No crash. EGL mtrack
      moves between one, two and four window buffers (9.9 / 19.7 / 39.5 MB)
      with no trend over 80 round trips; GL mtrack (2.2 to 2.5 MB) and the
      native heap (16 MB) stay where they were.
- [x] Rotate while in the foreground (12 rotations, no buffer of the old
      shape), and rotate while in the background then return.
- [x] Split screen: entered, the divider at five ratios, left. Right pictures
      throughout, same process.
- [x] Lock and unlock with the app in front (sleep and wake: see section 1).
- [x] Start a second instance of the activity and switch between them. **This
      failed, before the refactor as well, and is fixed** (`OnAppCmd`, the
      replaced instance's early return): bringing the older task back made both
      tasks black and the app stop responding. The older instance opened a
      display of its own (starting the process's renderer again in another
      context), and asked the newer activity's window for its insets under the
      lock both instances take, which deadlocked with the main thread. A
      replaced instance now answers no command but its own window going. The
      newer instance keeps its picture through any number of switches. **The
      older instance's own window is empty (black) for as long as its task
      lives**, as the loop's own comment says it is meant to be ("it draws nothing more
      ... and only waits for Android to destroy it");
      whether it should finish itself instead is still to decide.

## 3. Failed swaps (changed behaviour)

A failed `eglSwapBuffers` used to be retried three times back to back and then
never. It is now retried at once, then 0.1 s apart three times, then once a
second, until one succeeds (`PresentRetry`). The counter resets on every new
surface.

- [x] Normal use never logs `the frame was not shown (EGL error 0x…)`: not once
      in the whole run.
- [x] Provoke failures if you can. None came from the phone itself (15
      home-and-backs a quarter of a second apart, 12 rotations half a second
      apart, 6 sleep/wakes on an animating page, the split-screen resizes), so
      a throwaway build made every swap fail while a property was set. From the
      first frame, for 8 s: tried again 5 ms later, then 0.12 s apart three
      times, then once a second; the line logged at the first failure and the
      fifth; 0.8 % CPU meanwhile. The property cleared: the next try, under a
      second later, showed the right picture.
- [x] After such an episode a later window shows its first frame immediately:
      13 failed swaps, the app left while still failing and returned to, and
      the whole picture was up 0.5 s after the return, as without any failure.

## 4. Partial redraw (shared code now)

Extension detection and rectangle conversion moved to
`dil/support/dil_egl_damage.h`, shared with Linux. Extension names are now
matched as whole words.

- [x] Logcat at start shows the same three answers as before:
      `partial redraw (P14): buffer age yes, partial update yes, swap with damage yes`.
- [x] With `debug.dil.frames 1`: a blinking caret shows `partial 3 … drawn 0%
      of the screen`, the animation page `partial 60 … drawn 19%`; an idle
      screen builds no frames at all, and a tap on nothing shows `skipped 1`.
- [x] No stale pixels (samples/demo): a 2000-row list flung, a page scrolled, a
      menu, a popup and a drawer opened and closed, tabs switched -- after each,
      the picture equals the one drawn whole when the app is left and returned
      to. Text typed into a field: the same picture with `debug.dil.partial 0`.

## 5. Frame pacing and the divisor (shared code now)

`note_cost`, the divisor's period handling and "is this frame part of a run"
moved to `dil/runtime/dil_host_loop.h`. The run test now scales with the
refresh period and divisor instead of a fixed 0.1 s.

- [x] Smooth animation at the display's rate on a cheap screen, at 60 Hz and at
      90 Hz: `pace: every 1 refresh(es)`, every frame one period apart in
      SurfaceFlinger's record. The same figures as before at 60 Hz.
- [x] A deliberately heavy screen (`debug.dil.cost`) drops to every 2 (20 ms at
      60 Hz, 16 ms at 90 Hz) or 3 refreshes with the log line, every frame the
      same number of periods apart, and comes back to 1 about a second after
      the load ends.
- [x] 90 Hz to 60 Hz and back during an animation costing 14 ms a frame: every
      2 refreshes at 90 Hz, every 1 at 60 Hz within a second of the switch,
      every 2 again at 90 Hz.
- [x] A 1000 ms animation measures about 1000 ms (1017 in 1009 at 60 Hz, 1011
      in 1009 at 90 Hz).

## 6. No window: background work still runs

`idle_frame()` now calls the shared helper.

- [x] With the app in the background a network reply is handled when it
      arrives: samples/fetch's slow request (3 s), Home pressed at once, its
      handler ran 3.6 s later, 8 s before the app was returned to. (A `Timer`
      element does not count while the app is behind, before or after this
      work: 20 s away moved samples/demo's seconds by one.)
- [x] CPU is 0.0 % in the background when nothing is pending.

## 7. GL backend on GLES 3

The frame is now drawn by the shared walker (`draw_passes()` in
`dil/render/dil_backend_shared.h`) through `GlFrame`; vertex and index data go
into persistent buffers with `glBufferSubData`.

- [x] `samples/gfx`, the whole page at seven scroll offsets: paths, gradients,
      mipmapped images, layers, clipping. Every picture equal to the build
      before, pixel for pixel.
- [x] `samples/effects`: the same picture as before.
- [x] A ShaderEffect, with and without a vertex stage, and one that samples a
      second texture or another item's layer (the gfx page has each).
- [x] Layer blend modes that read the backdrop (the gfx page's two rows).
- [x] Stencil-then-cover path fills (the gfx page's crossing fills).
- [x] A long scroll through a large list (samples/demo, 2000 rows, ten flings,
      two runs each): build avg 1.41 / 1.88 ms before, 1.20 / 1.63 after; gpu
      max 0.36 / 0.48 before, 0.42 / 0.37 after; no slow frame either way.
      swap max 1.4 / 1.5 ms before, 2.2 / 2.2 after.
- [x] `render_to_rgba`: a Canvas reading its own pixels back
      (`getImageData` / `putImageData`, added to a copy of the gfx page): the
      right picture, equal to the build before, and the rest of the screen the
      same on the next whole frame.
- [ ] Mali and PowerVR: `glBufferSubData` streaming is the part most likely to
      behave differently per driver. **Untested: an Adreno alone.**

## rdil

The same changes were ported to rdil's Android host (`rdil/crates/rdil-host-android`,
`rdil-render`'s GL backend) and were only type-checked for `aarch64-linux-android`
too. Sections 1-7 apply to an rdil build as written, with these differences:

- the log tag is `rdil`, not `dilapp`;
- section 1's line reads "the renderer was started before the window came (N ms)"
  as well, and comes from `Egl::prepare` in `surface.rs`, called at the top of the
  loop in `app.rs` (after the screen is built);
- section 3: the error line is logged at the first failure and again at the
  fifth, as in DIL;
- the "first frame shown" line is under `dilstart`, as DIL's.

Use rdil's `samples/gfx` and `samples/effects` for section 7.

**Run on the same phone.** (rdil's gfx, effects and demo have DIL's package
names under another key: each swap is an uninstall and a fresh install, which
this phone confirms with a prompt of its own.) `samples/blank` and
`samples/perfguide` for the host, `samples/gfx`, `samples/effects` and
`samples/demo` for the rest:

- [x] 1: the early-start line (4 to 6 ms), a right first frame; TotalTime 194 /
      209 ms before and 197 / 200 after (blank), 210 / 222 and 224 / 217
      (perfguide): no change that shows.
- [x] 2: home, recents x20 (EGL and GL mtrack unchanged), sleep and wake, both
      rotation checks, a second instance (the newer one keeps its picture: rdil
      never had DIL's deadlock).
- [x] 3: no "not shown" line. 4: the same three answers, no frames while idle,
      no stale pixels after taps. 6: 0.0 % CPU behind.
- [x] 5 (samples/demo): the same figures as before at 60 Hz (every 1, 2 and 3
      refreshes at 0 / 10, 20 and 40 ms a frame, evenly apart); at 90 Hz every
      2 at 16 ms and 3 at 30 ms; 90 Hz to 60 and back under 14 ms a frame
      follows within a second; back to every refresh about a second after the
      load ends.
- [x] 7: the whole of `samples/gfx` at seven scroll offsets and
      `samples/effects`, every picture equal to the build before the port,
      pixel for pixel.
- [x] 1, more: first frame (`dilstart`) 73.9 / 72.6 ms before and 75.8 / 72.2
      after on blank, 126.1 / 125.2 and 123.1 / 123.3 on demo: rdil's start is
      no faster for the early renderer. Font scale 1.3 and 330 dpi on blank:
      the same pictures as before. Started with the screen off, then woken: the
      right picture. The fallback simulated as DIL's was (blank): no early
      line, no error, each leave logs "cannot be kept", the right picture
      after home, recents x20, sleep and a rotation behind.
- [x] 2, more: split screen (five ratios, left again).
- [x] 3: none from stress (15 home-and-backs, 12 rotations, 6 sleep/wakes on
      the animating page). Simulated: tried again at once, 0.1 s apart, then
      once a second, logged at the first and the fifth, 0.4 % CPU; the right
      picture within a second of the failures ending, and 0.5 s after a return
      that followed 13 failures. (One of the 0.1 s waits was 17 ms at start-up:
      another event woke the loop.)
- [x] 4, more (demo): a list flung, a page scrolled, a menu, a popup and a
      drawer opened and closed, tabs switched, text typed -- the picture a
      whole redraw gives. (Two runs of one mode can differ by one level in some
      forty text-edge pixels with the keyboard up, partial or whole alike.)
- [x] 7, more: list flings on demo, build avg 1.96 / 2.02 ms before, 1.90 /
      1.84 after, gpu max 0.23 / 0.22 and 0.29 / 0.25, no slow frame.
- [x] 6, the network reply (samples/fetch, 2026-12-25). **This failed and is
      fixed.** The slow request (3 s) sent and Home pressed at once: the loop
      woke behind and rdil-net ran its callback, but the screen's handler ran
      only as the app was returned to, 12 and 20 s later. A native callback
      reaches its screen through `self.me().with(..)`, which queues the closure
      for the screen's next built frame, and with no window no frame is built.
      `idle_frame()` in `rdil-host-android/src/app.rs` now builds the screen
      without drawing (as the loop does at Stop) when such closures are
      waiting. After: the handler ran 4.0 s after the request, 8 s before the
      return; 0.0 % CPU behind; the right picture on return. **The other rdil
      hosts queue the same way and were not looked at** (a minimised window on
      Windows, Linux and macOS).
- [x] 1, bundled fonts (samples/materialyou): Roboto Flex is in the picture
      taken as `am start -W` returns, and the same two seconds later. Checked
      against a throwaway build without the fonts, whose text is the system's
      (60 000 pixels differ).
- [x] 7, the Canvas read-back: a Canvas that draws its left half, reads it with
      `getImageData` and puts it on its right half, added to the top of a copy
      of the gfx page. The right picture, the rest of the screen the same after
      leaving and returning, and the whole app area equal, pixel for pixel, to
      the same page built from the commit before the port (`c572459`).

## Results

| Device | Android | GPU | Sections passed | Notes |
|---|---|---|---|---|
| Xiaomi 11 Lite 5G NE (2109119DG), 1080 x 2400, 60 / 90 Hz | 14 | Adreno (Snapdragon 778G) | DIL: 1 to 7. rdil: 1 to 7 | The EGL fallback and the failed swaps were simulated (throwaway builds). rdil's network reply behind failed and was fixed. Open: a real fallback device, Mali / PowerVR |
