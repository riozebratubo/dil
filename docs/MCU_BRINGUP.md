# Microcontrollers: what is left before DIL and rdil work on one

`docs/EMBEDDED.md` says what exists. This is the other list: what has to be written and
what has to be tried before a Raspberry Pi Pico 2 (RP2350) shows the thermostat and answers
a finger. It is ordered: each part assumes the one before it.

**Where things stand.** The firmware links for both trees and has never run. Everything
above the board -- the renderer, the host loop, the app -- is checked on a PC, pixel for
pixel. Everything below it -- start-up, memory, the panel, the pins -- is unchecked.

| | DIL | rdil |
|---|---|---|
| build | `tools\embedded\thermostat-pico.ps1 -FontBaked` | `tools\embedded\thermostat-pico.ps1` (in rdil) |
| flash | 634 KB | 901 KB |
| RAM before it starts | 10.4 KB | 2.6 KB |
| board code | `dil/embedded/dil_board_pico.cpp` | `crates/rdil-host-embedded/pico/rdil_board_pico.c` |

You need: a Pico 2, an ST7789 320x240 SPI panel, three push buttons, a USB-serial adapter
on the UART pins (or a debug probe, which is better), and optionally an FT6206-family or
XPT2046 touch layer. Pins are at the top of each board file.

---

## Part 1. To write before the first power-on

These are known from reading the linked firmware. Without them it will not get to a frame.

### 1.1 The stack is 2 KB -- blocker

Both firmwares use the Pico SDK's default stack: 2 KB, in a 4 KB region above main RAM
(`__StackLimit` 0x20080000, `__StackTop` 0x20082000 in both `.elf` files). A DIL frame --
layout recursing through the item tree, the software renderer's row buffers, `printf` --
needs far more. The first frame will overflow it and corrupt the heap or fault.

To do:

1. Measure what a frame needs. In the simulator build, record the lowest stack address
   reached during `thermostat-sim.ps1 -Check` (fill the stack with a pattern at start and
   scan it at exit, or sample the stack pointer in `board_flush`). Do the same in rdil's
   `MemoryBoard` run. A PC's frames are bigger than an ARM's, so the figure is an upper
   bound.
2. Give the firmware that much, with a margin. The SDK's stack region cannot simply be
   enlarged (`PICO_STACK_SIZE` is capped by the 4 KB scratch bank), so either
   - run the app on its own stack: a static array of the measured size, and `main()`
     switches the stack pointer to its top before calling `dil::embedded::run()` /
     `rdil_main()`; or
   - a custom linker script (`pico_set_linker_script`) that places the stack in main RAM.
3. Turn on a guard so an overflow is seen, not guessed at: `PICO_USE_STACK_GUARDS=1`, or
   an MPU region under the stack.

Done when: the firmware reports its stack high-water mark over the UART after a minute of
use, and it is under two thirds of what it was given.

### 1.2 Know the heap before trusting it

The heap is whatever RAM is left: about 500 KB. What the thermostat takes of it has not
been measured anywhere.

To do:

1. In the simulator, count live heap bytes at their peak (a counting `operator new` /
   `malloc` wrapper in the sim board; in rdil, a counting `GlobalAlloc` in a test build of
   `samples/thermostat`). Record: after start-up, after the first frame, peak during taps.
2. Add to that what the simulator already reports: the band buffer (12.8 KB), layers
   (0 for the thermostat; budgeted at 96 KB), a second glyph page if any size was not
   baked (64 KB).
3. In the firmware, print free heap after the first frame (`mallinfo()`), and what is
   left of it as the low-water mark.

Done when: peak use is under 60 % of the heap, and the number is in `docs/EMBEDDED.md`.

### 1.3 Running out of memory must say so

Today an allocation that fails ends in `abort()` (DIL) or a panic (rdil) -- on a board
with no console, a frozen screen.

To do: a last-resort handler in each board file (`std::set_new_handler` in DIL; the
existing `sys_panic` in rdil already prints) that writes one line to the UART and blinks
the on-board LED in a fixed pattern, so a dead board can be told from a slow one.

### 1.4 A serial console you can rely on

DIL's board calls `stdio_init_all()` but its CMake does not say where stdio goes; rdil's
says UART. Make both explicit (`pico_enable_stdio_uart(... 1)`), print a banner line as
the very first thing in `main()`, and check `log_error()` / `rdil_core::log` reach it.
Every later step is read off this line.

### 1.5 rdil only: the allocator before `main`

rdil's firmware routes Rust's allocator to the C library's `malloc` / `memalign`. Check in
the link map that `memalign` comes from newlib and that the SDK's `pico_malloc` wrappers
cover it (they wrap `malloc`, `calloc`, `realloc`, `free`); if they do not, add
`pico_malloc`'s panic-on-failure behaviour by hand or drop to `malloc` with over-allocation
for alignments above 8.

---

## Part 2. First power-on, in this order

Stop at the first step that fails; each has a usual cause.

| # | Try | Pass when | If not |
|---|---|---|---|
| 1 | Flash a blink program from the SDK | the LED blinks | board, cable, BOOTSEL |
| 2 | Flash `thermostat.uf2` by dragging it to the drive | the drive disappears and the banner line appears on the UART | the `.uf2` here is written by `tools/embedded/bin2uf2.py`, not picotool: flash the `.elf` with a probe, or build with `-Uf2`; if that works, fix the script |
| 3 | Read the UART through start-up | "first frame" is logged | a fault before it: stack (1.1); a silent stop: heap (1.2, 1.3) |
| 4 | Look at the panel | the thermostat, right way up, right colours | nothing: wiring, `DIL_PICO_PIN_*`, SPI too fast (`DIL_PICO_BAUD=20000000`); mirrored or turned: MADCTL (0x60) in `board_begin`; colours inverted: remove INVON (0x21); red and blue swapped: MADCTL bit 3 |
| 5 | Leave it alone for a minute | no frames are drawn (UART frame counter still) and the picture is stable | something asks for frames forever: find it with the simulator's frame count |
| 6 | Press the three buttons | focus moves, OK presses what has focus, the screen changes | pins, pull-ups, the 20 ms debounce in `board_poll` |
| 7 | Touch (if fitted) | a tap lands on what is under the finger, at all four corners | capacitive: `DIL_PICO_TOUCH_SWAP_XY` / `FLIP_X` / `FLIP_Y`; resistive: read the four corners with `DIL_PICO_TOUCH_LOG=1` and set `DIL_PICO_TOUCH_X0..Y1` |
| 8 | Drag the slider slowly, then fast | the handle follows, nothing is left behind on the panel | smears: a band's window (CASET/RASET) or the byte swap in `board_flush` |
| 9 | Run it for an hour, tapping now and then | free heap and stack high-water are where they were after a minute | a leak or fragmentation: compare with the PC's heap count over the same script |

Do steps 2 to 9 once for DIL and once for rdil. Keep the UART log of each run.

---

## Part 3. To write before it is usable, not just alive

### 3.1 Speed: measure, then decide

Nothing is known about frame time on the chip. On a PC a 640x520 frame takes about 3 ms;
a 150 MHz Cortex-M33 is somewhere between 30 and 100 times slower, and a full 320x240
frame is also 150 KB over SPI (about 25 ms at 62.5 MHz, on paper).

To do:

1. Time each frame on the device, split in two: drawing the bands, and sending them. Print
   the worst and the mean every few seconds.
2. If sending dominates: send bands by DMA (`hardware_dma`) from a second band buffer while
   the next band is drawn, and check the SPI clock the SDK actually set for the baud asked.
3. If drawing dominates: look for `double` on the frame path (the chip's FPU is
   single-precision; every `double` operation is a library call) and for text, which is
   the costliest thing the thermostat draws.
4. Set the board's `refresh_hz` (now 30) from what was measured, so animations are paced to
   what the panel can show.

Done when: a tap is answered within 100 ms and the slider follows a finger without
visible lag, with the numbers written down.

### 3.2 Things that run "on another thread"

With `DIL_NO_THREADS` a job handed to a worker runs inside the call that hands it over.
That is right for a decode; it is wrong for anything long, which now blocks the frame.

To do: list what the app actually posts to workers (search for `Worker`, `run_async`,
`SerialWorker` in the app and the controls it uses) and for each decide: fine inline, or
split into steps run from frame tasks. A `SerialWorker`'s periodic tick does not run at
all today -- give it one from the host loop if an app needs it. In rdil the same audit
applies to `rdil_core::background` and `worker`; only the picture decoder has been dealt
with.

### 3.3 Waking from sleep

Both boards wait by sleeping 5 ms and polling the pins. It works and wastes power.

To do: GPIO interrupts on the buttons and on the touch layer's interrupt line that end the
wait early (`board.wake` exists in DIL's `Board` for exactly this and is unset on the Pico;
rdil's `Board::wait` would return early), and a real low-power wait (`__wfi()` between
alarms) when nothing is due.

### 3.4 Keeping a setting

`DIL_EMBEDDED_NO_SETTINGS` is defined and `dil_platform_mcu.cpp` has no storage, so
nothing survives a power cycle. If the product needs a set-point remembered: a small
key-value store in the last flash sector (erase and program need interrupts off and must
not run from that flash: `flash_safe_execute`), behind the settings interface.

### 3.5 Touch in rdil's board

rdil's `rdil_board_pico.c` has buttons only. Port the two touch readers from
`dil_board_pico.cpp` (`touch_read` for FT6x36 and XPT2046, about 80 lines) and return them
as kinds 1 to 3 from `rdil_board_poll`, which `firmware.rs` already understands.

### 3.6 Text input

There is no on-screen keyboard in the embedded host and no USB host keyboard on the Pico.
An app with a text field needs one of them; the thermostat does not.

---

## Part 4. Particular to rdil

Read `crates/rdil-host-embedded/pico/README.md` first: Rust's standard library is built
for the chip as a platform it was not written for.

1. **Calls that panic there.** `Instant::now()`, `SystemTime::now()`, files, and sleeping
   threads are panics on this platform. The linked thermostat was read for them and has
   none, but an app that uses more of rdil may. After adding any feature to a firmware
   app, repeat the check: disassemble the `.elf` and list the callers of `Instant::now`,
   `SystemTime::now`, `std::fs` and `thread::sleep`. Worth turning into a script
   (`tools/embedded/`), since it is the only test of this there is short of the device.
2. **A firmware that links much too small** (tens of kilobytes of code) means start-up
   always panics and the optimiser removed the rest. Follow the last call of `rdil_main`.
3. **The toolchain pin.** The target file leans on the standard library's internals.
   Moving `rust-toolchain.toml` means rebuilding this firmware and re-reading it as in 1.
4. **Two copies of a glyph page.** Where glyphs are not baked, rdil's software renderer
   holds a glyph page twice (the atlas's and the texture's): 128 KB, not 64. Keep glyphs
   baked on the device, or give `soft.rs` a way to share the page.
5. **Size.** rdil has no build without TrueType code or picture decoders, which is most
   of the 270 KB between its firmware and DIL's. Port `FONT_BAKED` and `BAKE_IMAGES` if
   flash matters; the file format is already shared.

---

## Part 5. When to call it working

For each tree, on the device:

- [ ] starts from power-on to the first frame, and says how long it took
- [ ] stack high-water and heap low-water printed, with margin (1.1, 1.2)
- [ ] picture matches the simulator's (photograph it beside `build\thermostat-sim\fb.png`)
- [ ] buttons and touch act on the right things
- [ ] idle draws nothing; an hour of use moves neither memory figure
- [ ] frame time measured and a tap answered within 100 ms (3.1)
- [ ] out of memory and a panic each leave a line on the UART and a pattern on the LED

Then write the measured numbers into `docs/EMBEDDED.md` in place of "never run", and move
whatever of Part 3 the product needs from this file into its issues.

## Other chips

Nothing above the board file is specific to the RP2350. For another microcontroller the
list is: its panel and pins in a new board file, the same stack and heap work as Part 1,
and for rdil a target file like `thumbv8m.main-rdil-eabi.json` for its core. A chip with
less than about 256 KB of RAM will not hold the thermostat as it is: measure 1.2 first.
