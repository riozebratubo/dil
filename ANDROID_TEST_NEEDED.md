# Android: tests still needed

Written 2026-12-24, after the renderer/host unification work. Everything below
was changed on Android **without being built or run for Android**: the only
check so far is the NDK's clang with `-fsyntax-only` on
`dil/app/dil_app_android.cpp`, `dil/render/dil_gl.cpp` and
`dil/render/dil_gpu.cpp`. The same GL backend code was built and run on Linux
(OpenGL 3.3 through EGL), where screenshots are byte-identical to the ones
taken before the changes. GLES 3 on a phone has not seen it.

Delete this file once the list is done.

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

## 1. Renderer started before the window arrives (new, highest risk)

`AppLoop::prepare_display()` now creates the EGL display, config and context,
starts the renderer and loads the fonts before Android delivers the first
window. `init_display()` then only makes the surface.

- [ ] **Cold start works.** The first frame is correct (text present, right
      size, right fonts). Logcat shows
      `the renderer was started before the window came (N ms)` followed by the
      `dilstart` line `first frame shown N ms after the app started`.
- [ ] **Startup time.** Compare the `dilstart` figure with a build from before
      this change. It should be equal or lower. Record both numbers here.
- [ ] **Fonts and density.** Text is the same size as before on a high-density
      and a low-density screen, and with the system font scale changed. (The
      default font size is computed from the density before any window exists.)
- [ ] **Bundled fonts.** An app that ships its own fonts shows them in the first
      frame.
- [ ] **Fallback device.** On a device without `EGL_KHR_surfaceless_context`
      whose config has no pbuffer support, the early start must fail quietly
      and the window's arrival must do everything, as before. The "started
      before the window came" line is then absent and the app still starts.
      If no such device is at hand, note that this path is untested.
- [ ] **Window never comes / comes late.** Start the app with the screen off
      (`adb shell am start` on a locked device), then unlock. The app must show
      its first frame without a crash or a blank screen.

## 2. Leaving and returning (parked context)

The parked-context path existed before; the early start now feeds into it, and
`park_display()` reuses an existing 1×1 pbuffer instead of making a second.

- [ ] Home, then back to the app: no reload flash, pictures and text intact,
      no `the GL context did not outlive the window` in the log (or, if it
      appears, the app recovers with everything redrawn).
- [ ] Recents and back, 20 times quickly. No crash, no growing memory
      (`adb shell dumpsys meminfo <package>`, compare EGL/GL mtrack).
- [ ] Rotate while in the foreground, and rotate while in the background then
      return.
- [ ] Split screen: enter, resize the divider, leave.
- [ ] Lock and unlock with the app in front.
- [ ] Start a second instance of the activity (for example from a share intent
      or a launcher shortcut while it is running) and switch between them.
      The older instance must not blank the newer one. This case was flagged
      in review as possibly fragile and was **not** changed.

## 3. Failed swaps (changed behaviour)

A failed `eglSwapBuffers` used to be retried three times back to back and then
never. It is now retried at once, then 0.1 s apart three times, then once a
second, until one succeeds (`PresentRetry`). The counter resets on every new
surface.

- [ ] Normal use never logs `the frame was not shown (EGL error 0x…)`.
- [ ] Provoke failures if you can (rapid rotate / split-screen resize / quick
      home-and-back during an animation). If the line appears: the app must
      redraw correctly within about a second, and CPU must stay low while it
      waits (`adb shell top -p <pid>`), not a spinning core.
- [ ] After such an episode a later window (leave and return) shows its first
      frame immediately, not after a one-second delay.

## 4. Partial redraw (shared code now)

Extension detection and rectangle conversion moved to
`dil/support/dil_egl_damage.h`, shared with Linux. Extension names are now
matched as whole words.

- [ ] Logcat at start shows the same three answers as before on the same
      device: `partial redraw (P14): buffer age …, partial update …, swap with
      damage …`.
- [ ] With `debug.dil.frames 1`: a blinking caret or a small spinner shows
      `partial` > 0 and a small "drawn N% of the screen"; an idle screen shows
      frames `skipped`.
- [ ] No stale pixels: scroll a list, open and close a menu, type in a text
      field. Compare by eye with `debug.dil.partial 0`.

## 5. Frame pacing and the divisor (shared code now)

`note_cost`, the divisor's period handling and "is this frame part of a run"
moved to `dil/runtime/dil_host_loop.h`. The run test now scales with the
refresh period and divisor instead of a fixed 0.1 s.

- [ ] Smooth animation at the display's rate on a cheap screen:
      `pace: every 1 refresh(es)` in the frame log, and no
      `frames are shown every 2 refresh(es) now` line.
- [ ] A deliberately heavy screen (or a slow device) does drop to every 2
      refreshes with that log line, looks even, and **comes back to 1** within
      a second or so once the load ends.
- [ ] On a 120 Hz device, switch the display to 60 Hz (or let the system do it)
      during an animation: pacing follows without a stuck divisor.
- [ ] A 1000 ms animation measures about 1000 ms (`pace:` line, "animations
      moved N ms in M ms").

## 6. No window: background work still runs

`idle_frame()` now calls the shared helper.

- [ ] With the app in the background, a timer, a network reply or a playing
      track still advances (for example start a download or a Player, press
      Home, wait, return: the state has moved on).
- [ ] CPU is near zero in the background when nothing is pending.

## 7. GL backend on GLES 3

The frame is now drawn by the shared walker (`draw_passes()` in
`dil/render/dil_backend_shared.h`) through `GlFrame`; vertex and index data go
into persistent buffers with `glBufferSubData`.

- [ ] `samples/gfx`, every page: paths, gradients, mipmapped images, layers,
      clipping. Compare with screenshots from an older build.
- [ ] `samples/effects`: blur (small and large radius), shadow, colorize,
      brightness, contrast, nested layers, layer opacity.
- [ ] A ShaderEffect, with and without a vertex stage, and one that samples a
      second texture or another item's layer.
- [ ] Layer blend modes that read the backdrop (multiply, screen, overlay…),
      on the screen and inside another layer.
- [ ] Stencil-then-cover path fills inside a layer (complex paths, even-odd
      fill).
- [ ] A long scroll through a large list with images: no flicker, no missing
      glyphs, frame times no worse than before (`build avg` / `gpu max` in the
      frame log). Record before/after here if you have an older build.
- [ ] `render_to_rgba` users (item grabs, `--shot`-style captures if exposed):
      the picture is right and the screen is not disturbed afterwards (cached
      layers still valid on the next frame).
- [ ] Mali, Adreno and PowerVR if available: `glBufferSubData` streaming is the
      part most likely to behave differently per driver.

## rdil

The same changes were ported to rdil's Android host (`rdil/crates/rdil-host-android`,
`rdil-render`'s GL backend) and were only type-checked for `aarch64-linux-android`
too. Sections 1-7 apply to an rdil build as written, with these differences:

- the log tag is `rdil`, not `dilapp`;
- section 1's line reads "the renderer was started before the window came (N ms)"
  as well, and comes from `Egl::prepare` in `surface.rs`, called at the top of the
  loop in `app.rs` (after the screen is built);
- section 3: the error line is logged at the first failure and again at the
  fifth, as in DIL.

Use rdil's `samples/gfx` and `samples/effects` for section 7.

## Results

| Device | Android | GPU | Sections passed | Notes |
|---|---|---|---|---|
| | | | | |
