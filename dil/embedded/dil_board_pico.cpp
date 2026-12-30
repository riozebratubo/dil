// DIL - the Pico board: an RP2350 (Pico 2) with an ST7789 panel on SPI and no
// framebuffer. See dil_embedded.h.
//
// 520 KB of RAM is not room for a 320 x 240 frame at 16 bits (150 KB) beside
// an app's heap, so there is none: the host draws the rows that changed a band
// at a time into a buffer of DIL_PICO_BAND_ROWS rows (20: 12.8 KB) and each
// band goes straight out over SPI. What does not change is not sent.
//
// The wiring, each overridable with -D on the command line:
//
//   DIL_PICO_SPI        spi0     DIL_PICO_PIN_SCK   18    DIL_PICO_PIN_MOSI 19
//   DIL_PICO_PIN_CS     17       DIL_PICO_PIN_DC    20    DIL_PICO_PIN_RST  21
//   DIL_PICO_PIN_BL     22 (the backlight, driven high; -1 for none)
//   DIL_PICO_WIDTH 320  DIL_PICO_HEIGHT 240  (landscape: MADCTL 0x60)
//   DIL_PICO_BAUD       62500000
//
// Input here is three buttons to ground -- DIL_PICO_PIN_UP 2, _DOWN 3, _OK 4 --
// sent as the Up, Down and Return keys, which is enough to move the focus and
// press what has it.
//
// DIL_PICO_TOUCH_FT6X36=1 adds a capacitive touch layer of the FT6206 / FT6236
// / FT6336 family, on I2C at 0x38, one finger:
//
//   DIL_PICO_TOUCH_I2C  i2c0     DIL_PICO_PIN_SDA   4     DIL_PICO_PIN_SCL  5
//   DIL_PICO_TOUCH_SWAP_XY 1  DIL_PICO_TOUCH_FLIP_X 0  DIL_PICO_TOUCH_FLIP_Y 1
//
// (with it the OK button moves off pin 4: say DIL_PICO_PIN_OK). The layer
// reports in the glass's own portrait axes; the three settings turn that into
// the panel's landscape, and which way is right depends on how the module was
// put together -- a tap landing mirrored is one of them to change.
//
// DIL_PICO_TOUCH_XPT2046=1 adds a resistive one instead, an XPT2046 (or an
// ADS7846) on the panel's own SPI bus with a chip select of its own:
//
//   DIL_PICO_PIN_MISO 16   DIL_PICO_PIN_TCS 15   DIL_PICO_PIN_TIRQ 14 (-1: none)
//   DIL_PICO_TOUCH_X0 300  _X1 3800  _Y0 300  _Y1 3800     DIL_PICO_TOUCH_Z 200
//
// A resistive layer reads volts, not pixels: X0..X1 and Y0..Y1 are what it
// reads at the glass's two edges, of 4095, and every module's are its own.
// Define DIL_PICO_TOUCH_LOG=1 and the raw readings are printed while the
// glass is pressed; press the four corners and those are the numbers. Z is
// how hard a press has to be to count, where there is no TIRQ pin to say.
//
// Built, and never run, by whoever wrote it: the firmware links for a Pico 2
// (tools/embedded/thermostat-pico.ps1) on a machine with no board. The other
// half of the port is DIL's runtime itself with no operating system under it
// -- one thread, no file system -- which that build also proves compiles and
// links, and nothing more; see docs/EMBEDDED.md, "What is owed".

#if defined(PICO_BOARD) || defined(PICO_RP2350) || defined(PICO_RP2040)

#include "dil/embedded/dil_embedded.h"
#include "dil/runtime/dil_keycodes.h"

#include "hardware/gpio.h"
#include "hardware/spi.h"
#include "pico/stdlib.h"
#include "pico/time.h"
#if defined(DIL_PICO_TOUCH_FT6X36) && DIL_PICO_TOUCH_FT6X36
#include "hardware/i2c.h"
#define DIL_PICO_TOUCH 1
#define DIL_PICO_TOUCH_I2C_LAYER 1
#elif defined(DIL_PICO_TOUCH_XPT2046) && DIL_PICO_TOUCH_XPT2046
#include <stdio.h>
#define DIL_PICO_TOUCH 1
#define DIL_PICO_TOUCH_I2C_LAYER 0
#else
#define DIL_PICO_TOUCH 0
#define DIL_PICO_TOUCH_I2C_LAYER 0
#endif

#include <string.h>

#ifndef DIL_PICO_SPI
#define DIL_PICO_SPI spi0
#endif
#ifndef DIL_PICO_PIN_SCK
#define DIL_PICO_PIN_SCK 18
#endif
#ifndef DIL_PICO_PIN_MOSI
#define DIL_PICO_PIN_MOSI 19
#endif
#ifndef DIL_PICO_PIN_CS
#define DIL_PICO_PIN_CS 17
#endif
#ifndef DIL_PICO_PIN_DC
#define DIL_PICO_PIN_DC 20
#endif
#ifndef DIL_PICO_PIN_RST
#define DIL_PICO_PIN_RST 21
#endif
#ifndef DIL_PICO_PIN_BL
#define DIL_PICO_PIN_BL 22
#endif
#ifndef DIL_PICO_WIDTH
#define DIL_PICO_WIDTH 320
#endif
#ifndef DIL_PICO_HEIGHT
#define DIL_PICO_HEIGHT 240
#endif
#ifndef DIL_PICO_BAUD
#define DIL_PICO_BAUD 62500000
#endif
#ifndef DIL_PICO_BAND_ROWS
#define DIL_PICO_BAND_ROWS 20
#endif
#ifndef DIL_PICO_LAYER_BUDGET
#define DIL_PICO_LAYER_BUDGET (96 * 1024)
#endif
#ifndef DIL_PICO_TOUCH_I2C
#define DIL_PICO_TOUCH_I2C i2c0
#endif
#ifndef DIL_PICO_PIN_SDA
#define DIL_PICO_PIN_SDA 4
#endif
#ifndef DIL_PICO_PIN_SCL
#define DIL_PICO_PIN_SCL 5
#endif
#ifndef DIL_PICO_TOUCH_SWAP_XY
#define DIL_PICO_TOUCH_SWAP_XY 1
#endif
#ifndef DIL_PICO_TOUCH_FLIP_X
#define DIL_PICO_TOUCH_FLIP_X 0
#endif
#ifndef DIL_PICO_TOUCH_FLIP_Y
#define DIL_PICO_TOUCH_FLIP_Y 1
#endif
#if DIL_PICO_TOUCH_I2C_LAYER && !defined(DIL_PICO_PIN_OK)
#define DIL_PICO_PIN_OK 6   // 4 is the touch layer's SDA
#endif
#ifndef DIL_PICO_PIN_MISO
#define DIL_PICO_PIN_MISO 16
#endif
#ifndef DIL_PICO_PIN_TCS
#define DIL_PICO_PIN_TCS 15
#endif
#ifndef DIL_PICO_PIN_TIRQ
#define DIL_PICO_PIN_TIRQ 14
#endif
#ifndef DIL_PICO_TOUCH_X0
#define DIL_PICO_TOUCH_X0 300
#endif
#ifndef DIL_PICO_TOUCH_X1
#define DIL_PICO_TOUCH_X1 3800
#endif
#ifndef DIL_PICO_TOUCH_Y0
#define DIL_PICO_TOUCH_Y0 300
#endif
#ifndef DIL_PICO_TOUCH_Y1
#define DIL_PICO_TOUCH_Y1 3800
#endif
#ifndef DIL_PICO_TOUCH_Z
#define DIL_PICO_TOUCH_Z 200
#endif
#ifndef DIL_PICO_TOUCH_LOG
#define DIL_PICO_TOUCH_LOG 0
#endif
#ifndef DIL_PICO_PIN_UP
#define DIL_PICO_PIN_UP 2
#endif
#ifndef DIL_PICO_PIN_DOWN
#define DIL_PICO_PIN_DOWN 3
#endif
#ifndef DIL_PICO_PIN_OK
#define DIL_PICO_PIN_OK 4
#endif

namespace {

using dil::embedded::Display;
using dil::embedded::Event;

void command(uint8_t cmd, const uint8_t* data, size_t n)
{
    gpio_put(DIL_PICO_PIN_CS, 0);
    gpio_put(DIL_PICO_PIN_DC, 0);
    spi_write_blocking(DIL_PICO_SPI, &cmd, 1);
    if (n)
    {
        gpio_put(DIL_PICO_PIN_DC, 1);
        spi_write_blocking(DIL_PICO_SPI, data, n);
    }
    gpio_put(DIL_PICO_PIN_CS, 1);
}

void command1(uint8_t cmd, uint8_t arg) { command(cmd, &arg, 1); }

bool board_begin(Display& d)
{
    stdio_init_all();

    spi_init(DIL_PICO_SPI, DIL_PICO_BAUD);
    gpio_set_function(DIL_PICO_PIN_SCK, GPIO_FUNC_SPI);
    gpio_set_function(DIL_PICO_PIN_MOSI, GPIO_FUNC_SPI);
    for (int pin : { DIL_PICO_PIN_CS, DIL_PICO_PIN_DC, DIL_PICO_PIN_RST })
    {
        gpio_init((uint)pin);
        gpio_set_dir((uint)pin, GPIO_OUT);
        gpio_put((uint)pin, 1);
    }
    for (int pin : { DIL_PICO_PIN_UP, DIL_PICO_PIN_DOWN, DIL_PICO_PIN_OK })
    {
        gpio_init((uint)pin);
        gpio_set_dir((uint)pin, GPIO_IN);
        gpio_pull_up((uint)pin);
    }

    // The ST7789: a reset, out of sleep, 16 bits a pixel, landscape, on.
    gpio_put(DIL_PICO_PIN_RST, 0);
    sleep_ms(20);
    gpio_put(DIL_PICO_PIN_RST, 1);
    sleep_ms(120);
    command(0x01, nullptr, 0);   // SWRESET
    sleep_ms(150);
    command(0x11, nullptr, 0);   // SLPOUT
    sleep_ms(120);
    command1(0x3A, 0x55);        // COLMOD: RGB565
    command1(0x36, 0x60);        // MADCTL: landscape
    command(0x21, nullptr, 0);   // INVON: most ST7789 modules want it
    command(0x13, nullptr, 0);   // NORON
    command(0x29, nullptr, 0);   // DISPON
    sleep_ms(20);
#if DIL_PICO_PIN_BL >= 0
    gpio_init(DIL_PICO_PIN_BL);
    gpio_set_dir(DIL_PICO_PIN_BL, GPIO_OUT);
    gpio_put(DIL_PICO_PIN_BL, 1);
#endif

#if DIL_PICO_TOUCH_I2C_LAYER
    i2c_init(DIL_PICO_TOUCH_I2C, 400000);
    gpio_set_function(DIL_PICO_PIN_SDA, GPIO_FUNC_I2C);
    gpio_set_function(DIL_PICO_PIN_SCL, GPIO_FUNC_I2C);
    gpio_pull_up(DIL_PICO_PIN_SDA);
    gpio_pull_up(DIL_PICO_PIN_SCL);
#elif DIL_PICO_TOUCH
    gpio_set_function(DIL_PICO_PIN_MISO, GPIO_FUNC_SPI);
    gpio_init(DIL_PICO_PIN_TCS);
    gpio_set_dir(DIL_PICO_PIN_TCS, GPIO_OUT);
    gpio_put(DIL_PICO_PIN_TCS, 1);
#if DIL_PICO_PIN_TIRQ >= 0
    gpio_init(DIL_PICO_PIN_TIRQ);
    gpio_set_dir(DIL_PICO_PIN_TIRQ, GPIO_IN);
    gpio_pull_up(DIL_PICO_PIN_TIRQ);
#endif
#endif

    d.width        = DIL_PICO_WIDTH;
    d.height       = DIL_PICO_HEIGHT;
    d.dpi          = 160;
    d.format       = dil::soft::PixelFormat::RGB565;
    d.pixels       = nullptr;
    d.band_rows    = DIL_PICO_BAND_ROWS;
    d.refresh_hz   = 30;   // a full frame is 150 KB over the bus: no faster
    d.layer_budget = DIL_PICO_LAYER_BUDGET;
    return true;
}

// A band to the panel: its window, then its pixels. The panel takes the high
// byte of a pixel first and the renderer wrote the machine's (low first), so
// each row goes out through a small buffer, swapped.
void board_flush(int x, int y, int w, int h, const void* pixels)
{
    const uint8_t ca[4] = { (uint8_t)(x >> 8), (uint8_t)x, (uint8_t)((x + w - 1) >> 8), (uint8_t)(x + w - 1) };
    const uint8_t ra[4] = { (uint8_t)(y >> 8), (uint8_t)y, (uint8_t)((y + h - 1) >> 8), (uint8_t)(y + h - 1) };
    command(0x2A, ca, 4);   // CASET
    command(0x2B, ra, 4);   // RASET
    const uint8_t ramwr = 0x2C;
    gpio_put(DIL_PICO_PIN_CS, 0);
    gpio_put(DIL_PICO_PIN_DC, 0);
    spi_write_blocking(DIL_PICO_SPI, &ramwr, 1);
    gpio_put(DIL_PICO_PIN_DC, 1);
    const uint8_t* in = (const uint8_t*)pixels;
    uint8_t        out[128];
    size_t         left = (size_t)w * (size_t)h * 2;
    while (left)
    {
        const size_t n = left < sizeof out ? left : sizeof out;
        for (size_t i = 0; i + 1 < n; i += 2)
        {
            out[i]     = in[i + 1];
            out[i + 1] = in[i];
        }
        spi_write_blocking(DIL_PICO_SPI, out, n);
        in += n;
        left -= n;
    }
    gpio_put(DIL_PICO_PIN_CS, 1);
}

double board_now()
{
    return (double)time_us_64() * 1e-6;
}

#if DIL_PICO_TOUCH_I2C_LAYER
// The capacitive layer: whether a finger is down, and where in the glass's
// own axes. False when it does not answer.
bool touch_read(bool& down, int& rx, int& ry)
{
    // From TD_STATUS: how many fingers, then the first one's X and Y, twelve
    // bits each under the event's and the finger's own bits.
    uint8_t reg = 0x02, b[5] = {};
    if (i2c_write_timeout_us(DIL_PICO_TOUCH_I2C, 0x38, &reg, 1, true, 2000) != 1 ||
        i2c_read_timeout_us(DIL_PICO_TOUCH_I2C, 0x38, b, 5, false, 4000) != 5)
        return false;
    const int fingers = b[0] & 0x0F;
    down = fingers >= 1 && fingers <= 2;
    rx   = ((b[1] & 0x0F) << 8) | b[2];
    ry   = ((b[3] & 0x0F) << 8) | b[4];
    return true;
}
#elif DIL_PICO_TOUCH
// One conversion of the resistive layer: the command, then twelve bits in the
// two bytes after it.
int xpt_read(uint8_t command)
{
    uint8_t tx[3] = { command, 0, 0 }, rx[3] = {};
    spi_write_read_blocking(DIL_PICO_SPI, tx, rx, 3);
    return ((rx[1] << 8) | rx[2]) >> 3 & 0x0FFF;
}

// The resistive layer: whether it is pressed, and where, in pixels of the
// glass's own axes -- the readings stretched from the calibration's edges.
bool touch_read(bool& down, int& rx, int& ry)
{
#if DIL_PICO_PIN_TIRQ >= 0
    if (gpio_get(DIL_PICO_PIN_TIRQ))
    {
        down = false;   // the pen line is high: nothing on the glass
        return true;
    }
#endif
    // The panel wants the bus fast and this slow; and it must not hear this.
    spi_set_baudrate(DIL_PICO_SPI, 2000000);
    gpio_put(DIL_PICO_PIN_TCS, 0);
    const int z1 = xpt_read(0xB1), z2 = xpt_read(0xC1);
    // The first reading after the plates switch has not settled: one is
    // thrown away, and the middle of the next three is the one kept.
    int xs[3], ys[3];
    xpt_read(0xD1);
    for (int& x : xs)
        x = xpt_read(0xD1);
    xpt_read(0x91);
    for (int& y : ys)
        y = xpt_read(0x91);
    xpt_read(0x90);   // powered down again, the pen line working
    gpio_put(DIL_PICO_PIN_TCS, 1);
    spi_set_baudrate(DIL_PICO_SPI, DIL_PICO_BAUD);

    auto middle = [](const int* v) {
        const int lo = v[0] < v[1] ? v[0] : v[1], hi = v[0] < v[1] ? v[1] : v[0];
        return v[2] < lo ? lo : (v[2] > hi ? hi : v[2]);
    };
    const int x = middle(xs), y = middle(ys);
    down = z1 + 4095 - z2 >= DIL_PICO_TOUCH_Z;
#if DIL_PICO_TOUCH_LOG
    if (down)
        printf("touch: x %d y %d (z %d)\n", x, y, z1 + 4095 - z2);
#endif
    // The glass is the panel upright: its short side is the panel's height.
    rx = (x - DIL_PICO_TOUCH_X0) * DIL_PICO_HEIGHT / (DIL_PICO_TOUCH_X1 - DIL_PICO_TOUCH_X0);
    ry = (y - DIL_PICO_TOUCH_Y0) * DIL_PICO_WIDTH / (DIL_PICO_TOUCH_Y1 - DIL_PICO_TOUCH_Y0);
    return true;
}
#endif

#if DIL_PICO_TOUCH
// The finger, read every 10 ms at most: down, where it moved to, up. False
// when nothing changed, and when the layer does not answer.
bool touch_poll(Event& e)
{
    static bool     was_down = false;
    static float    was_x = 0.0f, was_y = 0.0f;
    static uint64_t last = 0;
    const uint64_t  t = time_us_64();
    if (t - last < 10000)
        return false;
    last = t;
    bool down = false;
    int  rx = 0, ry = 0;
    if (!touch_read(down, rx, ry))
        return false;
    float x = was_x, y = was_y;
    if (down)
    {
        // The glass is the panel upright: its short side is the height here.
#if DIL_PICO_TOUCH_SWAP_XY
        int       tx = ry, ty = rx;
        const int w = DIL_PICO_WIDTH, h = DIL_PICO_HEIGHT;
#else
        int       tx = rx, ty = ry;
        const int w = DIL_PICO_WIDTH, h = DIL_PICO_HEIGHT;
#endif
#if DIL_PICO_TOUCH_FLIP_X
        tx = w - 1 - tx;
#endif
#if DIL_PICO_TOUCH_FLIP_Y
        ty = h - 1 - ty;
#endif
        x = (float)(tx < 0 ? 0 : (tx >= w ? w - 1 : tx)) + 0.5f;
        y = (float)(ty < 0 ? 0 : (ty >= h ? h - 1 : ty)) + 0.5f;
    }
    if (down == was_down && (!down || (x == was_x && y == was_y)))
        return false;
    e      = Event{};
    e.kind = down ? (was_down ? Event::Move : Event::Down) : Event::Up;
    e.x    = x;
    e.y    = y;
    was_down = down;
    was_x    = x;
    was_y    = y;
    return true;
}
#endif

// The buttons, as keys: each change once, after it has held for 20 ms.
bool board_poll(Event& e)
{
#if DIL_PICO_TOUCH
    if (touch_poll(e))
        return true;
#endif
    static const int pins[3] = { DIL_PICO_PIN_UP, DIL_PICO_PIN_DOWN, DIL_PICO_PIN_OK };
    static const int keys[3] = { dil::keys::Key_Up, dil::keys::Key_Down, dil::keys::Key_Return };
    static bool      down[3] = {};
    static uint64_t  since[3] = {};
    const uint64_t   t = time_us_64();
    for (int i = 0; i < 3; ++i)
    {
        const bool now_down = !gpio_get((uint)pins[i]);
        if (now_down == down[i])
        {
            since[i] = t;
            continue;
        }
        if (t - since[i] < 20000)
            continue;
        down[i]  = now_down;
        since[i] = t;
        e        = Event{};
        e.kind   = now_down ? Event::KeyDown : Event::KeyUp;
        e.key    = keys[i];
        return true;
    }
    return false;
}

// Nothing to sleep on but the clock: a button is looked at every 5 ms.
void board_wait(double seconds)
{
    const uint32_t ms = seconds < 0.0 || seconds > 0.005 ? 5u : (uint32_t)(seconds * 1000.0);
    if (ms)
        sleep_ms(ms);
}

} // namespace

int main()
{
    dil::embedded::Board b;
    b.begin = &board_begin;
    b.flush = &board_flush;
    b.poll  = &board_poll;
    b.now   = &board_now;
    b.wait  = &board_wait;
    return dil::embedded::run(b);
}

#endif // a Pico
