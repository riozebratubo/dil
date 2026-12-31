# DIL without a GPU: the software renderer and embedded boards

DIL draws with a GPU on every phone and desktop it runs on. This is the other
way to draw, for what has none: a Linux board that boots straight into its app,
a microcontroller with a panel on a bus, and a test run on a machine with no
graphics context.

**Status (2026-12-30).** Everything here is built; nothing has run on a device.

| | built | run |
|---|---|---|
| the software renderer | yes | yes: on Windows, against OpenGL and against rdil's |
| the embedded host | yes | yes: in the simulator |
| the Linux board | yes: a static aarch64 executable, 1.7 MB stripped | **no** |
| the Pico board and DIL on no operating system | yes: RP2350 firmware, 634 KB of flash with fonts and pictures baked, 803 KB without | **no** |

The two that have not run were cross-compiled from Windows, where there is no
Linux and no board. What to check first on each is at the end, and
`docs/MCU_BRINGUP.md` is the full list for a microcontroller: what is still to
write, and the bring-up steps in order.

## 1. What it is

Three pieces, each usable without the next:

| piece | where | what it is |
|---|---|---|
| the software renderer | `dil/render/dil_soft.h` | a draw list drawn on the CPU, into memory |
| the embedded host | `dil/app/dil_app_embedded.cpp` | one frame loop for any device with a panel and no window system |
| a board | `dil/embedded/dil_board_*.cpp` | where the pixels go and where touches come from: all a new device writes |

A build with `-DDIL_SOFT=ON` has no GPU backend in it at all. Its draw list
keeps what it was asked for -- a rectangle, a glyph, a rounded rectangle --
instead of the triangles a GPU wants, and the renderer draws those a row at a
time. An app's `.dil` files and its C++ do not change.

What it draws: everything the GPU backends do, with one exception. **A
`ShaderEffect` is not run.** Its shader is GLSL; its source is drawn as it is,
and the log says so once.

Against OpenGL, on the sample apps' pages, every page without a `ShaderEffect`
is within a tenth of a percent of its pixels: the anti-aliased edges, worked
out differently (`tests\soft-render\soft-shots.ps1`).

## 2. An app for a board

```cmake
cmake_minimum_required(VERSION 3.22)
project(thermostat VERSION 1.0.0 LANGUAGES CXX C)
include(${CMAKE_CURRENT_SOURCE_DIR}/../../dil/CMakeLists.txt)

dil_embedded_app(thermostat
    SOURCES main.cpp
    DIL     ${CMAKE_CURRENT_SOURCE_DIR}/thermostat.dil
    APP_ID  org.dil.thermostat
    BOARD   sim)          # sim, linuxfb, pico, or NONE for a board of your own
```

`main.cpp` is the same `dil_main()` as on any target. `-DDIL_BOARD=linuxfb` on
the command line overrides `BOARD`, so one project builds for the simulator and
for the device. The app's fonts are carried in the program (`FONTS`, DIL's own
Roboto Flex by default): there are no system fonts to find.

[`samples/thermostat`](../samples/thermostat) is this app.

## 3. The simulator

```powershell
.\tools\embedded\thermostat-sim.ps1                       # a 320 x 240 panel, in a window
.\tools\embedded\thermostat-sim.ps1 --panel 480x320 --bands 0 --format 8888
.\tools\embedded\thermostat-sim.ps1 -Check                # unattended: pictures, and two checks
```

A window standing in for the panel, with the device's limits kept: the panel's
pixel format, frames sent a band at a time when `--bands` is not 0, and a
ceiling on what layers may take (`--budget`). As it ends it prints what the
device would have needed -- frames built and shown, bytes sent to the panel,
the band buffer's size, the most the layers took.

## 4. Two kinds of display

- **With a framebuffer** (Linux; a microcontroller with RAM to spare): the host
  draws what changed into it, and the board shows it.
- **Without** (a panel on SPI, 520 KB of RAM): the host draws the rows that
  changed a band at a time into a buffer of a few rows -- 20 rows of a 320-wide
  RGB565 panel are 12.8 KB -- and each band goes straight to the panel.

Both draw only what changed since the last frame, and both come to the same
pixels.

**The glyph atlas** is the other thing that takes memory: a page of glyphs is
256 pixels a side in an embedded build (64 KB; a phone's is 1024), read by the
renderer where the font system keeps it, so it is held once. `FONT_PAGE 512`
on `dil_embedded_app()` for a screen with a lot of large text. The thermostat
needs one page: 12.8 KB of band and 64 KB of glyphs is all its display takes.

**Layers need memory of their own.** `layer.enabled`, an opacity on a group, a
blur, a shadow: each is drawn into a buffer the size of the layer first, at
four bytes a pixel. A board sets `Display::layer_budget`; a layer there is no
room for is drawn without its effect where that is possible, and left out
otherwise, and the log says so once. On a small device, write screens without
them: a `RectangularShadow` and a gradient need none.

## 5. A board of your own

`dil/embedded/dil_embedded.h` is the whole interface: `begin()` fills in a
`Display`, `flush()` or a framebuffer takes pixels, `poll()` gives touches and
keys, `now()` is a clock, `wait()` sleeps. `dil_board_pico.cpp` is 240 lines and
is the one to copy for a panel on a bus; `dil_board_sim.cpp` for anything with a
framebuffer.

## 6. Checking the renderer

| what | how |
|---|---|
| the renderer alone | `.\tools\soft\soft-probe.ps1` -- draws a sheet of everything, checks bands against the whole frame and each pixel format |
| against OpenGL, on real screens | `.\tests\soft-render\soft-shots.ps1` -- the sample apps' pages by both, compared; pairs in `build\soft-shots-diff` |
| any test suite, with no graphics context | configure it with `-DDIL_SOFT=ON`: `grab()` then needs no window |

## 7. Building for a device

```powershell
.\tools\embedded\thermostat-linuxfb.ps1 -Fetch     # once: Arm's aarch64 GCC into build\toolchains
.\tools\embedded\thermostat-linuxfb.ps1            # build\thermostat-linuxfb\thermostat.stripped
.\tools\embedded\thermostat-pico.ps1 -Fetch        # once: an arm-none-eabi GCC and the Pico SDK
.\tools\embedded\thermostat-pico.ps1               # build\thermostat-pico\thermostat.elf and .bin
```

**Linux.** `dil/cmake/embedded-linux-gcc.cmake` is the toolchain file: any GNU
cross-compiler (`-DDIL_EMBEDDED_GCC`, `-DDIL_EMBEDDED_TRIPLE`). The program is
linked statically, so one file goes on the board whatever its image has.

**A microcontroller.** `BOARD pico` builds the runtime for a target with no
operating system: one thread (`dil/embedded/dil_no_threads.h` gives the C++
library the lock and thread names it lacks -- work "handed to another thread"
is done by the call that hands it over), no sockets and no directories
(`DIL_BARE_METAL` leaves those files out), and `dil_platform_mcu.cpp` for the
platform. The thermostat comes to 634 KB of flash and 10.4 KB of RAM before it
starts, of a Pico 2's 4 MB and 520 KB, built as below; in the simulator its
display takes a 12.8 KB band more. The script also writes `thermostat.uf2`
(`tools/embedded/bin2uf2.py`), the file a Pico held in BOOTSEL takes as a
drive.

**Fonts made ahead of time.** A device draws a glyph from an atlas page (64 KB
of memory, filled as text is first shown), from a font file (45 KB a face,
once `FONT_SUBSET` has cut it to the characters the app's `.dil` files write)
read by the TrueType code. All three can be left at home:

```powershell
.\tools\embedded\thermostat-sim.ps1 -Bake          # run once in the simulator: build\thermostat-glyphs.bin
.\tools\embedded\thermostat-pico.ps1 -FontBaked    # firmware that carries that file and no fonts
```

- `-Bake` runs the app in the simulator and writes out the atlas page -- every
  character its faces have, at every size and weight the run drew -- and, for
  each face, the numbers laying text out takes: its characters, their
  advances, its kerning pairs, its line metrics (`dil/render/dil_font_baked.h`
  is the file's format).
- `dil_embedded_app(... GLYPHS <file>)` carries the file in the program. The
  page is drawn from flash: no page in memory (the simulator's report says
  `0 bytes of memory, 1 page(s) baked`) and no glyph to make on the first frame.
- `FONT_BAKED` beside it leaves out the font files and everything that reads
  them: text is laid out from the file's own tables. A size the run never drew
  is drawn from the nearest it did, scaled -- soft at the edges, never missing.

Why a run, and not dilc alone: which sizes an app draws text at comes out of
its theme, its scale and its bindings, which only running it settles. The
check is that it changes nothing: `thermostat-sim.ps1 -FontBaked -Check`
draws the same pixels as the build with fonts in it, before and after taps.

**Pictures made ahead of time.** `BAKE_IMAGES` has dilc decode every PNG and
JPEG a `.dil` names when the app is built (`dilc --bake-images`) and carry the
pixels, which the software renderer draws from where they lie: no copy of a
picture in memory, and no decoder in the program. Four bytes a pixel of flash.
A picture named any other way -- a source worked out while running -- is then
not shown. The thermostat's leaf is 6.4 KB either way: of memory without it,
of flash with it.

**A panel mounted turned.** `Display::rotation` (90, 180, 270) on a board with
a framebuffer: the app is laid out in the turned size, the host turns what it
draws and turns touches back. `DIL_ROTATE` on the Linux board, `--rotate` in
the simulator. A panel on a bus is turned by its controller instead.

**Touch on a Pico.** `-Define DIL_PICO_TOUCH_FT6X36=1` adds an FT6206-family
capacitive layer on I2C, `-Define DIL_PICO_TOUCH_XPT2046=1` a resistive one on
the panel's SPI bus; see `dil_board_pico.cpp` for their pins, the settings
that match their axes to the panel's, and how a resistive layer's edges are
read off the device (`DIL_PICO_TOUCH_LOG`).

**Keyboards on Linux.** A board that reads `/dev/input` gets a key's number
and nothing else, so the layout is DIL's (`dil/embedded/dil_keymap.h`): `us`,
`gb`, `de`, `fr`, `es`, `it`, `pt` and `br` built in, with AltGr, Caps Lock
and dead keys, chosen by `DIL_KEYMAP` or from `LANG`; any other from a file
`DIL_KEYMAP` names. `tools\embedded\keymap-test.ps1` checks what they type;
the tables are written by `tools/embedded/gen_keymap.py`.

## 8. What is owed

**On a Linux board, in this order:** `DIL_FB=1` on `/dev/fb0` (the simpler
path); KMS with nothing else holding the screen; a page flip that does not
tear; touch coordinates landing where the finger is; the mouse's arrow; a
clean return to the console on Ctrl+C; `DIL_ROTATE`; a key or two of the
layout in use that the tables have wrong, since they were written from the
national standards and not typed on.

**On a Pico:** that it starts at all -- the heap the runtime needs against the
RAM there is has only been measured in the simulator; the panel's
initialisation and colours (`dil_board_pico.cpp` assumes an ST7789 that wants
inversion); the three buttons; that the drive takes the `.uf2` this tree
writes without picotool; a touch layer, whose axes are a guess until a finger
says otherwise, and for the resistive one its edges. Not written: a
`SerialWorker`'s tick, which has no thread to run on.

**Not done.** A wide blur is run on a reduced copy but is still the slowest
thing there is. Fast frames are off in a software build. Pictures are carried
at four bytes a pixel whatever the panel's format.

**rdil.** All of it is ported, and held against this tree:

- rdil-render's `soft` feature is the renderer. rdil's
  `tests\soft-render\soft-shots.ps1` draws the twelve pages above with it and
  with rdil's OpenGL, with the same differences as here, and against this
  tree's own software pictures, with none: not a pixel on any page.
- `crates/rdil-host-embedded` is the host: the board trait, the loop, turned
  panels, the mouse's arrow, the keyboard layouts (the same generated tables),
  a board in memory its tests run on, and the Linux board, type-checked for
  aarch64 Linux.
- `samples/thermostat` there is this thermostat, from the same `.dil`. On a
  board in memory it draws the pixels the simulator here draws, before and
  after taps, and the glyph file it bakes is this one's, byte for byte.
- It builds as RP2350 firmware too (`tools\embedded\thermostat-pico.ps1`
  there: 901 KB with its glyphs baked, 803 KB without), by a route its `crates/rdil-host-embedded/pico/README.md`
  explains: Rust's standard library has no microcontroller target, and is
  built for the Pico as its thinnest platform.

rdil has no build without TrueType code and none without picture decoders:
its firmware carries its fonts, cut to the app's characters.
