// DIL on a device with a panel and no window system: the board.
//
// A phone and a desktop each have a host of their own (dil/app), written
// around what their system gives them. A Linux board that draws straight into
// its framebuffer and a microcontroller with a panel on a bus give next to
// nothing, and the same next to nothing: somewhere to put pixels, a touch
// panel or a few keys, and a clock. So they share one host
// (dil/app/dil_app_embedded.cpp) -- the frame loop, drawn on demand, by the
// software renderer (dil/render/dil_soft.h) -- over this: a Board, which is
// all a new device has to write.
//
// Three come with DIL:
//
//   dil_board_sim.cpp       a window on a desktop, standing in for a panel:
//                           what an app is written and looked at with
//   dil_board_linuxfb.cpp   Linux with no window system: DRM/KMS dumb
//                           buffers, else /dev/fb0; evdev for input
//   dil_board_pico.cpp      an RP2350 with an SPI panel and no framebuffer
//
// A display is one of two kinds, and the host draws each its own way:
//
//   with a framebuffer   `pixels` is the whole frame, kept by the board. The
//                        host draws what changed into it and says which part
//                        that was (frame_end()). `buffer_age` tells it what
//                        the buffer holds: 1 for the frame before (one buffer,
//                        or a copy), 2 where two are flipped, 0 for nothing
//                        that can be relied on (drawn whole).
//   without              `pixels` is null and `band_rows` says how much the
//                        host may hold at a time. It draws the rows that
//                        changed a band at a time into a buffer of its own --
//                        band_rows x the width that changed -- and hands each
//                        to flush(), which sends it to the panel.
//
// One thread. Everything here is called from the loop.
#pragma once

#include "dil/render/dil_soft.h"

#include <stddef.h>
#include <stdint.h>

namespace dil {
namespace embedded {

struct Display
{
    int width = 0, height = 0;   // pixels

    // How big a pixel is: 160 makes a dp one pixel, as on a phone's baseline
    // screen. A 2.8" 320 x 240 panel is about 143; most small ones are drawn
    // at 160 whatever they measure, so a 48 dp button is 48 pixels.
    int dpi = 160;

    soft::PixelFormat format = soft::PixelFormat::RGB565;

    // How often the panel can show a frame: an animation is drawn no faster.
    // 60 unless the board knows better (a panel on a slow bus may take 30).
    int refresh_hz = 60;

    // The framebuffer, or null (see above).
    void* pixels     = nullptr;
    int   stride     = 0;
    int   buffer_age = 1;

    // With no framebuffer: rows a band. The host's buffer is this many rows
    // of the panel's width at most, in `format`.
    int band_rows = 0;

    // How many bytes the layers of a frame may take (soft::set_layer_budget):
    // 0 for no limit, which is right wherever there is a framebuffer's worth
    // of memory to spare.
    size_t layer_budget = 0;

    // A panel mounted turned: how far the picture is turned clockwise on it,
    // 0, 90, 180 or 270. `width` and `height` stay the panel's own; the app is
    // laid out in the turned size, the host turns what it draws on its way
    // into `pixels` and turns the pointer's events back. Only where there is
    // a framebuffer: a panel on a bus is turned by its own controller.
    int rotation = 0;
};

// What the board saw. A touch panel sends Down, Move and Up with `id` the
// finger; a mouse the same with id 0 and `mouse` set, and Move with nothing
// held is a hover.
struct Event
{
    enum Kind : uint8_t
    {
        None,
        Down,
        Move,
        Up,
        Wheel,     // `wheel` notches, at (x, y)
        KeyDown,   // `key` (dil_keycodes.h), `mods`, `text` what it types (UTF-8), `repeat`
        KeyUp,
        Quit,      // the app is to end (a signal, the simulator's window closed)
    };

    Kind    kind = None;
    int     id   = 0;
    float   x = 0.0f, y = 0.0f;   // pixels
    bool    mouse  = false;
    uint8_t button = 1;           // dil::kLeftButton
    float   wheel  = 0.0f;
    int     key = 0, mods = 0;
    bool    repeat = false;
    char    text[8] = {};
};

struct Board
{
    // The panel brought up and `d` filled in. False: there is none, and the
    // app ends with what the board logged.
    bool (*begin)(Display& d) = nullptr;

    // Before a frame is drawn: the buffer it goes into and its age, where
    // they change from frame to frame (two buffers flipped). May be null.
    // False: no frame now (the panel is off, the console was switched away);
    // the host tries again when something next asks for a frame.
    bool (*frame_begin)(Display& d) = nullptr;

    // With no framebuffer: w x h pixels in the display's format, their top-left
    // at (x, y), rows `w` pixels apart, to the panel. The bands of a frame come
    // top to bottom, all with the same x and w.
    void (*flush)(int x, int y, int w, int h, const void* pixels) = nullptr;

    // The frame is drawn: show it. (x, y, w, h) is what changed -- nothing is
    // outside it -- for a board that copies or sends only that; w is 0 for a
    // frame that changed nothing, which is then not shown.
    void (*frame_end)(int x, int y, int w, int h) = nullptr;

    // The next thing that happened, or false when nothing has.
    bool (*poll)(Event& e) = nullptr;

    // Seconds, from anywhere, never going back.
    double (*now)() = nullptr;

    // Nothing to do for `seconds` (under 0: for as long as nothing happens):
    // sleep until then or until poll() would have something. Returning early
    // is always right; a board with nothing to sleep on may return at once.
    void (*wait)(double seconds) = nullptr;

    // From any thread: make a wait() under way return now (work finished on
    // another thread has something to show). Null on a board with one thread,
    // or with none to wake: the host then never waits longer than a 20th of
    // a second while anything else could be running.
    void (*wake)() = nullptr;

    // The app is ending.
    void (*end)() = nullptr;
};

// The app run on `board`: what a board's own entry point -- main(), wWinMain,
// the firmware's -- returns from. The process's exit code.
int run(const Board& board, int argc = 0, char** argv = nullptr);

// A face of the app's own text, carried in the program (dil_embedded.cmake
// writes the calls): there are no system fonts to look for. Before run().
void add_font(const char* name, int weight, const unsigned char* data, size_t size);

// The app's glyphs made ahead of time (font::adopt_baked(); dil_embedded_app()'s
// GLYPHS writes the call): what a run in the simulator wrote with
// --bake-glyphs. Before run().
void add_glyphs(const unsigned char* data, size_t size);
// ...and not used after all: for the run that makes them again.
void ignore_glyphs();

} // namespace embedded
} // namespace dil
