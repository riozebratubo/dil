// DIL - the Linux board: a screen with no window system. See dil_embedded.h.
//
// For a board that boots straight into its app: no X, no Wayland, no GPU
// asked for. Nothing is linked but libc -- the kernel's own interfaces, by
// ioctl:
//
//   the screen   DRM/KMS first: the first connected connector at its
//                preferred mode, two dumb buffers flipped on the vertical
//                blank, so nothing tears. Where there is no KMS driver,
//                /dev/fb0 (fbdev), drawn in place.
//   input        evdev: every /dev/input/event* that is a touch screen, a
//                mouse or a keyboard. Touch is multi-touch (protocol B) or a
//                single point; keys by the layout DIL_KEYMAP names.
//
// What it reads from the environment:
//
//   DIL_DRM_DEVICE   the card (/dev/dri/card0)
//   DIL_FB_DEVICE    the framebuffer (/dev/fb0); DIL_FB=1 skips KMS
//   DIL_ROTATE       90, 180 or 270: the picture turned that far clockwise,
//                    for a panel mounted turned
//   DIL_KEYMAP       the keyboard's layout: us gb de fr es it pt br, or a file
//                    (dil_keymap.h has the format). Without it, LANG's.
//   DIL_DPI          what a dp is (160: one pixel). Without it, the panel's
//                    own size when the connector says it, else 160.
//   DIL_ROTATE       not yet: a panel mounted turned is drawn as it scans.
//
// The process needs the devices: the `video` and `input` groups, or root, and
// to be the DRM master -- nothing else may hold the screen (stop the console's
// getty on that VT, or start from it).
//
// Built, and never run, by whoever wrote it: cross-compiled from a machine
// with no Linux (tools/embedded/thermostat-linuxfb.ps1). Read it with that in
// mind, and see docs/EMBEDDED.md, "What is owed", for what to check first.

#if defined(__linux__) && !defined(__ANDROID__)

#include "dil/embedded/dil_embedded.h"
#include "dil/embedded/dil_keymap.h"
#include "dil/runtime/dil_keycodes.h"
#include "dil/runtime/dil_log.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/eventfd.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

#include <drm/drm.h>
#include <drm/drm_mode.h>
#include <linux/fb.h>
#include <linux/input.h>
#include <linux/kd.h>

#include <deque>
#include <string>
#include <vector>

namespace {

using dil::embedded::Display;
using dil::embedded::Event;

#define LOGI(...) ::dil::log_info("dil", __VA_ARGS__)
#define LOGE(...) ::dil::log_error("dil", __VA_ARGS__)

//-- the screen -----------------------------------------------------------------

struct Buffer
{
    uint32_t handle = 0, fb = 0, pitch = 0;
    size_t   size   = 0;
    void*    map    = nullptr;
};

int      g_drm = -1;
uint32_t g_crtc = 0, g_connector = 0;
Buffer   g_buf[2];
int      g_front = 0;          // the buffer on screen
int      g_drawn = 0;          // frames flipped so far, to 2
bool     g_flip_pending = false;
drm_mode_crtc g_saved_crtc;
bool     g_have_saved = false;

int   g_fb = -1;
void* g_fb_map  = nullptr;
size_t g_fb_size = 0;

int  g_tty = -1;
int  g_wake = -1;
volatile sig_atomic_t g_term = 0;

int g_w = 0, g_h = 0;

int xioctl(int fd, unsigned long req, void* arg)
{
    int r;
    do
        r = ioctl(fd, req, arg);
    while (r < 0 && (errno == EINTR || errno == EAGAIN));
    return r;
}

bool make_buffer(Buffer& b, int w, int h)
{
    drm_mode_create_dumb c;
    memset(&c, 0, sizeof c);
    c.width  = (uint32_t)w;
    c.height = (uint32_t)h;
    c.bpp    = 32;
    if (xioctl(g_drm, DRM_IOCTL_MODE_CREATE_DUMB, &c) < 0)
        return false;
    b.handle = c.handle;
    b.pitch  = c.pitch;
    b.size   = (size_t)c.size;

    drm_mode_fb_cmd f;
    memset(&f, 0, sizeof f);
    f.width  = (uint32_t)w;
    f.height = (uint32_t)h;
    f.pitch  = b.pitch;
    f.bpp    = 32;
    f.depth  = 24;
    f.handle = b.handle;
    if (xioctl(g_drm, DRM_IOCTL_MODE_ADDFB, &f) < 0)
        return false;
    b.fb = f.fb_id;

    drm_mode_map_dumb m;
    memset(&m, 0, sizeof m);
    m.handle = b.handle;
    if (xioctl(g_drm, DRM_IOCTL_MODE_MAP_DUMB, &m) < 0)
        return false;
    b.map = mmap(nullptr, b.size, PROT_READ | PROT_WRITE, MAP_SHARED, g_drm, (off_t)m.offset);
    if (b.map == MAP_FAILED)
    {
        b.map = nullptr;
        return false;
    }
    memset(b.map, 0, b.size);
    return true;
}

// KMS: the first connected connector, its first (preferred) mode, a CRTC it
// can use, two buffers. `mm_w`: how wide the panel says it is, or 0.
bool begin_drm(drm_mode_modeinfo& mode, uint32_t& mm_w)
{
    const char* dev = getenv("DIL_DRM_DEVICE");
    g_drm = open(dev && *dev ? dev : "/dev/dri/card0", O_RDWR | O_CLOEXEC);
    if (g_drm < 0)
        return false;

    drm_mode_card_res res;
    memset(&res, 0, sizeof res);
    if (xioctl(g_drm, DRM_IOCTL_MODE_GETRESOURCES, &res) < 0 || res.count_connectors == 0 || res.count_crtcs == 0)
        return false;
    std::vector<uint32_t> conns(res.count_connectors), crtcs(res.count_crtcs), encs(res.count_encoders),
        fbs(res.count_fbs);
    res.connector_id_ptr = (uint64_t)(uintptr_t)conns.data();
    res.crtc_id_ptr      = (uint64_t)(uintptr_t)crtcs.data();
    res.encoder_id_ptr   = (uint64_t)(uintptr_t)encs.data();
    res.fb_id_ptr        = (uint64_t)(uintptr_t)fbs.data();
    if (xioctl(g_drm, DRM_IOCTL_MODE_GETRESOURCES, &res) < 0)
        return false;

    for (uint32_t id : conns)
    {
        drm_mode_get_connector c;
        memset(&c, 0, sizeof c);
        c.connector_id = id;
        if (xioctl(g_drm, DRM_IOCTL_MODE_GETCONNECTOR, &c) < 0 || c.connection != 1 || c.count_modes == 0)
            continue;
        std::vector<drm_mode_modeinfo> modes(c.count_modes);
        std::vector<uint32_t>          cencs(c.count_encoders), props(c.count_props);
        std::vector<uint64_t>          vals(c.count_props);
        drm_mode_get_connector c2;
        memset(&c2, 0, sizeof c2);
        c2.connector_id    = id;
        c2.count_modes     = c.count_modes;
        c2.count_encoders  = c.count_encoders;
        c2.count_props     = c.count_props;
        c2.modes_ptr       = (uint64_t)(uintptr_t)modes.data();
        c2.encoders_ptr    = (uint64_t)(uintptr_t)cencs.data();
        c2.props_ptr       = (uint64_t)(uintptr_t)props.data();
        c2.prop_values_ptr = (uint64_t)(uintptr_t)vals.data();
        if (xioctl(g_drm, DRM_IOCTL_MODE_GETCONNECTOR, &c2) < 0 || c2.count_modes == 0)
            continue;
        mode = modes[0];
        for (const drm_mode_modeinfo& m : modes)
            if (m.type & DRM_MODE_TYPE_PREFERRED)
            {
                mode = m;
                break;
            }
        // The CRTC: the one its encoder drives now, else the first an encoder of it may use.
        uint32_t crtc = 0;
        if (c2.encoder_id)
        {
            drm_mode_get_encoder e;
            memset(&e, 0, sizeof e);
            e.encoder_id = c2.encoder_id;
            if (xioctl(g_drm, DRM_IOCTL_MODE_GETENCODER, &e) == 0)
                crtc = e.crtc_id;
        }
        for (size_t k = 0; !crtc && k < cencs.size(); ++k)
        {
            drm_mode_get_encoder e;
            memset(&e, 0, sizeof e);
            e.encoder_id = cencs[k];
            if (xioctl(g_drm, DRM_IOCTL_MODE_GETENCODER, &e) < 0)
                continue;
            for (size_t i = 0; i < crtcs.size(); ++i)
                if (e.possible_crtcs & (1u << i))
                {
                    crtc = crtcs[i];
                    break;
                }
        }
        if (!crtc)
            continue;
        g_connector = id;
        g_crtc      = crtc;
        mm_w        = c2.mm_width;
        break;
    }
    if (!g_connector)
        return false;

    if (!make_buffer(g_buf[0], mode.hdisplay, mode.vdisplay) || !make_buffer(g_buf[1], mode.hdisplay, mode.vdisplay))
        return false;

    memset(&g_saved_crtc, 0, sizeof g_saved_crtc);
    g_saved_crtc.crtc_id = g_crtc;
    g_have_saved         = xioctl(g_drm, DRM_IOCTL_MODE_GETCRTC, &g_saved_crtc) == 0;

    drm_mode_crtc s;
    memset(&s, 0, sizeof s);
    s.crtc_id            = g_crtc;
    s.fb_id              = g_buf[0].fb;
    s.set_connectors_ptr = (uint64_t)(uintptr_t)&g_connector;
    s.count_connectors   = 1;
    s.mode               = mode;
    s.mode_valid         = 1;
    if (xioctl(g_drm, DRM_IOCTL_MODE_SETCRTC, &s) < 0)
    {
        LOGE("KMS: the mode could not be set (%s); is another program the DRM master?", strerror(errno));
        return false;
    }
    g_front = 0;
    return true;
}

bool begin_fbdev(fb_var_screeninfo& v, fb_fix_screeninfo& f)
{
    const char* dev = getenv("DIL_FB_DEVICE");
    g_fb = open(dev && *dev ? dev : "/dev/fb0", O_RDWR | O_CLOEXEC);
    if (g_fb < 0)
        return false;
    if (ioctl(g_fb, FBIOGET_VSCREENINFO, &v) < 0 || ioctl(g_fb, FBIOGET_FSCREENINFO, &f) < 0)
        return false;
    if (v.bits_per_pixel != 32 && v.bits_per_pixel != 16)
    {
        LOGE("fbdev: %u bits a pixel; DIL draws 32 (XRGB8888) or 16 (RGB565)", v.bits_per_pixel);
        return false;
    }
    g_fb_size = (size_t)f.line_length * (size_t)v.yres_virtual;
    g_fb_map  = mmap(nullptr, g_fb_size, PROT_READ | PROT_WRITE, MAP_SHARED, g_fb, 0);
    if (g_fb_map == MAP_FAILED)
    {
        g_fb_map = nullptr;
        return false;
    }
    return true;
}

//-- input ----------------------------------------------------------------------

struct Slot
{
    int   id = -1;         // the tracking id, -1: no finger
    float x = 0.0f, y = 0.0f;
    bool  down = false;    // told to the host
    bool  moved = false;
};

struct Device
{
    int  fd = -1;
    bool touch = false, multi = false, mouse = false, keys = false;
    int  min_x = 0, max_x = 0, min_y = 0, max_y = 0;
    Slot slots[10];
    int  slot = 0;
    bool touching = false, was_touching = false;   // single-point: BTN_TOUCH
};

std::vector<Device> g_devs;
std::deque<Event>   g_events;
float               g_mx = 0.0f, g_my = 0.0f;   // the mouse
int                 g_mods = 0;

bool has_bit(const unsigned long* bits, int bit)
{
    return (bits[(size_t)bit / (sizeof(long) * 8)] >> ((size_t)bit % (sizeof(long) * 8))) & 1ul;
}

void open_inputs()
{
    DIR* d = opendir("/dev/input");
    if (!d)
        return;
    while (dirent* e = readdir(d))
    {
        if (strncmp(e->d_name, "event", 5) != 0)
            continue;
        const std::string path = std::string("/dev/input/") + e->d_name;
        const int         fd   = open(path.c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0)
            continue;
        unsigned long ev[4] = {}, abs[4] = {}, rel[4] = {}, key[(KEY_MAX + 1) / (sizeof(long) * 8) + 1] = {};
        ioctl(fd, EVIOCGBIT(0, sizeof ev), ev);
        ioctl(fd, EVIOCGBIT(EV_ABS, sizeof abs), abs);
        ioctl(fd, EVIOCGBIT(EV_REL, sizeof rel), rel);
        ioctl(fd, EVIOCGBIT(EV_KEY, sizeof key), key);
        Device dev;
        dev.fd    = fd;
        dev.multi = has_bit(ev, EV_ABS) && has_bit(abs, ABS_MT_POSITION_X) && has_bit(abs, ABS_MT_POSITION_Y);
        dev.touch = dev.multi || (has_bit(ev, EV_ABS) && has_bit(abs, ABS_X) && has_bit(abs, ABS_Y) &&
                                  has_bit(key, BTN_TOUCH));
        dev.mouse = has_bit(ev, EV_REL) && has_bit(rel, REL_X) && has_bit(rel, REL_Y) && has_bit(key, BTN_LEFT);
        dev.keys  = has_bit(ev, EV_KEY) && has_bit(key, KEY_A) && has_bit(key, KEY_ENTER);
        if (!dev.touch && !dev.mouse && !dev.keys)
        {
            close(fd);
            continue;
        }
        if (dev.touch)
        {
            input_absinfo ax, ay;
            memset(&ax, 0, sizeof ax);
            memset(&ay, 0, sizeof ay);
            ioctl(fd, EVIOCGABS(dev.multi ? ABS_MT_POSITION_X : ABS_X), &ax);
            ioctl(fd, EVIOCGABS(dev.multi ? ABS_MT_POSITION_Y : ABS_Y), &ay);
            dev.min_x = ax.minimum;
            dev.max_x = ax.maximum;
            dev.min_y = ay.minimum;
            dev.max_y = ay.maximum;
        }
        LOGI("input: %s (%s%s%s)", path.c_str(), dev.touch ? "touch " : "", dev.mouse ? "mouse " : "",
             dev.keys ? "keys" : "");
        g_devs.push_back(dev);
    }
    closedir(d);
}

float scale_axis(int v, int lo, int hi, int size)
{
    if (hi <= lo)
        return (float)v;
    return ((float)(v - lo) + 0.5f) * (float)size / (float)(hi - lo + 1);
}

void push_pointer(Event::Kind k, int id, float x, float y, bool mouse)
{
    Event e;
    e.kind  = k;
    e.id    = id;
    e.x     = x;
    e.y     = y;
    e.mouse = mouse;
    g_events.push_back(e);
}

// The keyboard's layout (dil_keymap.h): DIL_KEYMAP -- one of the built-in
// names, or a layout file -- else the one LANG's country has, else US.
dil::embedded::Keymap   g_keymap_file;
dil::embedded::KeyTyper g_typer;
bool                    g_altgr_key = false;   // the layout has an AltGr level
bool                    g_altgr     = false;   // ...and the key is down

void choose_keymap()
{
    using namespace dil::embedded;
    const Keymap* map  = nullptr;
    const char*   want = getenv("DIL_KEYMAP");
    if (want && *want)
    {
        map = keymap_named(want);
        if (!map)
        {
            char why[160] = "";
            if (keymap_load(want, g_keymap_file, why, sizeof why))
                map = &g_keymap_file;
            else
                LOGE("keyboard: DIL_KEYMAP=%s is neither a layout (us gb de fr es it pt br) nor a file that reads: %s",
                     want, why);
        }
    }
    if (!map)
        map = keymap_for_locale(getenv("LANG"));
    if (!map)
        map = keymap_named("us");
    g_typer.map = map;
    g_altgr_key = keymap_has_altgr(*map);
    LOGI("keyboard: the %s layout", map->name);
}

int key_code(int code)
{
    using namespace dil::keys;
    switch (code)
    {
    case KEY_ESC:       return Key_Back;
    case KEY_TAB:       return Key_Tab;
    case KEY_BACKSPACE: return Key_Backspace;
    case KEY_ENTER:
    case KEY_KPENTER:   return Key_Return;
    case KEY_DELETE:    return Key_Delete;
    case KEY_HOME:      return Key_Home;
    case KEY_END:       return Key_End;
    case KEY_LEFT:      return Key_Left;
    case KEY_UP:        return Key_Up;
    case KEY_RIGHT:     return Key_Right;
    case KEY_DOWN:      return Key_Down;
    case KEY_BACK:      return Key_Back;
    default:            return 0;
    }
}

void on_key(int code, int value)
{
    using namespace dil::keys;
    const bool down = value != 0;
    int        mod  = 0;
    if (code == KEY_LEFTSHIFT || code == KEY_RIGHTSHIFT)
        mod = ShiftModifier;
    else if (code == KEY_LEFTCTRL || code == KEY_RIGHTCTRL)
        mod = ControlModifier;
    else if (code == KEY_RIGHTALT && g_altgr_key)
    {
        g_altgr = down;   // the third level, not an Alt
        return;
    }
    else if (code == KEY_LEFTALT || code == KEY_RIGHTALT)
        mod = AltModifier;
    if (mod)
    {
        g_mods = down ? (g_mods | mod) : (g_mods & ~mod);
        return;
    }
    if (code == KEY_CAPSLOCK)
    {
        if (value == 1)
            g_typer.caps = !g_typer.caps;
        return;
    }
    Event e;
    e.kind   = down ? Event::KeyDown : Event::KeyUp;
    e.mods   = g_mods;
    e.repeat = value == 2;
    e.key    = key_code(code);
    // The key is named by what it types unshifted in this layout -- Ctrl+Z is
    // the key that types z -- and what it types now is the layout's to say:
    // the level, Caps Lock, a dead key before it.
    const bool     shift = (g_mods & ShiftModifier) != 0;
    const char32_t base  = g_typer.at(code, false, false);
    if (!e.key && base && base < 0x80)
        e.key = base >= U'a' && base <= U'z' ? (int)base - 32 : (int)base;
    else if (!e.key && base)
        e.key = (int)base;
    if (!e.key)
        return;
    if (down && !(g_mods & (ControlModifier | AltModifier)))
        g_typer.type(code, shift, g_altgr, e.text);
    g_events.push_back(e);
}

void read_device(Device& d)
{
    input_event ev[32];
    for (;;)
    {
        const ssize_t n = read(d.fd, ev, sizeof ev);
        if (n < (ssize_t)sizeof(input_event))
            break;
        for (size_t i = 0; i < (size_t)n / sizeof(input_event); ++i)
        {
            const input_event& e = ev[i];
            if (e.type == EV_ABS && d.multi)
            {
                Slot& s = d.slots[d.slot];
                if (e.code == ABS_MT_SLOT)
                    d.slot = e.value < 0 ? 0 : (e.value > 9 ? 9 : e.value);
                else if (e.code == ABS_MT_TRACKING_ID)
                    s.id = e.value;
                else if (e.code == ABS_MT_POSITION_X)
                {
                    s.x     = scale_axis(e.value, d.min_x, d.max_x, g_w);
                    s.moved = true;
                }
                else if (e.code == ABS_MT_POSITION_Y)
                {
                    s.y     = scale_axis(e.value, d.min_y, d.max_y, g_h);
                    s.moved = true;
                }
            }
            else if (e.type == EV_ABS && d.touch)
            {
                Slot& s = d.slots[0];
                if (e.code == ABS_X)
                {
                    s.x     = scale_axis(e.value, d.min_x, d.max_x, g_w);
                    s.moved = true;
                }
                else if (e.code == ABS_Y)
                {
                    s.y     = scale_axis(e.value, d.min_y, d.max_y, g_h);
                    s.moved = true;
                }
            }
            else if (e.type == EV_REL && d.mouse)
            {
                if (e.code == REL_X)
                    g_mx += (float)e.value;
                else if (e.code == REL_Y)
                    g_my += (float)e.value;
                else if (e.code == REL_WHEEL)
                {
                    Event w;
                    w.kind  = Event::Wheel;
                    w.x     = g_mx;
                    w.y     = g_my;
                    w.wheel = (float)e.value;
                    g_events.push_back(w);
                    continue;
                }
                g_mx = g_mx < 0.0f ? 0.0f : (g_mx > (float)(g_w - 1) ? (float)(g_w - 1) : g_mx);
                g_my = g_my < 0.0f ? 0.0f : (g_my > (float)(g_h - 1) ? (float)(g_h - 1) : g_my);
                push_pointer(Event::Move, 0, g_mx, g_my, true);
            }
            else if (e.type == EV_KEY)
            {
                if (e.code == BTN_TOUCH && d.touch && !d.multi)
                    d.touching = e.value != 0;
                else if (e.code == BTN_LEFT && d.mouse)
                    push_pointer(e.value ? Event::Down : Event::Up, 0, g_mx, g_my, true);
                else if (d.keys && e.code < BTN_MISC)
                    on_key(e.code, e.value);
            }
            else if (e.type == EV_SYN && e.code == SYN_REPORT && d.touch)
            {
                // One report: every finger's state is whole now.
                if (d.multi)
                {
                    for (int k = 0; k < 10; ++k)
                    {
                        Slot& s = d.slots[k];
                        if (s.id >= 0 && !s.down)
                        {
                            s.down = true;
                            push_pointer(Event::Down, k, s.x, s.y, false);
                        }
                        else if (s.id >= 0 && s.moved)
                            push_pointer(Event::Move, k, s.x, s.y, false);
                        else if (s.id < 0 && s.down)
                        {
                            s.down = false;
                            push_pointer(Event::Up, k, s.x, s.y, false);
                        }
                        s.moved = false;
                    }
                }
                else
                {
                    Slot& s = d.slots[0];
                    if (d.touching && !d.was_touching)
                        push_pointer(Event::Down, 0, s.x, s.y, false);
                    else if (d.touching && s.moved)
                        push_pointer(Event::Move, 0, s.x, s.y, false);
                    else if (!d.touching && d.was_touching)
                        push_pointer(Event::Up, 0, s.x, s.y, false);
                    d.was_touching = d.touching;
                    s.moved        = false;
                }
            }
        }
    }
}

// A page flip's event, when one is waiting: the flip is done.
void read_drm()
{
    if (g_drm < 0)
        return;
    char    buf[256];
    ssize_t n = read(g_drm, buf, sizeof buf);
    for (ssize_t at = 0; n > 0 && at + (ssize_t)sizeof(drm_event) <= n;)
    {
        drm_event e;
        memcpy(&e, buf + at, sizeof e);
        if (e.type == DRM_EVENT_FLIP_COMPLETE)
            g_flip_pending = false;
        if (e.length < sizeof e)
            break;
        at += (ssize_t)e.length;
    }
}

//-- the board ------------------------------------------------------------------

double board_now()
{
    timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + (double)t.tv_nsec * 1e-9;
}

void on_signal(int) { g_term = 1; }

bool board_begin(Display& d)
{
    signal(SIGPIPE, SIG_IGN);
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = &on_signal;
    sigaction(SIGINT, &sa, nullptr);
    sigaction(SIGTERM, &sa, nullptr);

    g_wake = eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);

    int         dpi  = 0;
    const char* edpi = getenv("DIL_DPI");
    if (edpi && *edpi)
        dpi = atoi(edpi);

    const char* only_fb = getenv("DIL_FB");
    drm_mode_modeinfo mode;
    uint32_t          mm_w = 0;
    memset(&mode, 0, sizeof mode);
    if (!(only_fb && *only_fb == '1') && begin_drm(mode, mm_w))
    {
        g_w          = mode.hdisplay;
        g_h          = mode.vdisplay;
        d.format     = dil::soft::PixelFormat::BGRX8888;
        d.pixels     = g_buf[1].map;   // the one not on screen
        d.stride     = (int)g_buf[1].pitch;
        d.buffer_age = 0;
        d.refresh_hz = mode.vrefresh > 0 ? (int)mode.vrefresh : 60;
        if (!dpi && mm_w > 0)
            dpi = (int)((float)g_w * 25.4f / (float)mm_w + 0.5f);
        LOGI("screen: KMS %d x %d at %d Hz", g_w, g_h, d.refresh_hz);
    }
    else
    {
        if (g_drm >= 0)
        {
            close(g_drm);
            g_drm = -1;
        }
        fb_var_screeninfo v;
        fb_fix_screeninfo f;
        memset(&v, 0, sizeof v);
        memset(&f, 0, sizeof f);
        if (!begin_fbdev(v, f))
        {
            LOGE("no screen: neither KMS (/dev/dri/card0) nor fbdev (/dev/fb0) could be opened: %s", strerror(errno));
            return false;
        }
        g_w          = (int)v.xres;
        g_h          = (int)v.yres;
        d.format     = v.bits_per_pixel == 16 ? dil::soft::PixelFormat::RGB565 : dil::soft::PixelFormat::BGRX8888;
        d.pixels     = (uint8_t*)g_fb_map + (size_t)v.yoffset * f.line_length + (size_t)v.xoffset * (v.bits_per_pixel / 8);
        d.stride     = (int)f.line_length;
        d.buffer_age = 1;
        if (!dpi && v.width > 0 && v.width < 100000)
            dpi = (int)((float)g_w * 25.4f / (float)v.width + 0.5f);
        LOGI("screen: fbdev %d x %d, %u bits a pixel", g_w, g_h, v.bits_per_pixel);
    }
    d.width  = g_w;
    d.height = g_h;
    d.dpi    = dpi >= 120 ? dpi : 160;
    // A panel mounted turned: the picture turned to match.
    const char* turned = getenv("DIL_ROTATE");
    if (turned && *turned)
        d.rotation = atoi(turned);

    // The console stops drawing text over the app, and takes no keys of ours.
    g_tty = open("/dev/tty0", O_RDWR | O_CLOEXEC);
    if (g_tty >= 0)
        ioctl(g_tty, KDSETMODE, KD_GRAPHICS);

    g_mx = (float)g_w * 0.5f;
    g_my = (float)g_h * 0.5f;
    choose_keymap();
    open_inputs();
    return true;
}

bool board_frame_begin(Display& d)
{
    if (g_drm < 0)
        return true;
    // The last flip has to be on screen before its old buffer is drawn into.
    for (int tries = 0; g_flip_pending && tries < 100; ++tries)
    {
        pollfd p = { g_drm, POLLIN, 0 };
        if (poll(&p, 1, 20) > 0)
            read_drm();
    }
    if (g_flip_pending)
        return false;
    const Buffer& back = g_buf[1 - g_front];
    d.pixels     = back.map;
    d.stride     = (int)back.pitch;
    // The buffer not on screen was drawn two frames ago, once both have been.
    d.buffer_age = g_drawn >= 2 ? 2 : 0;
    return true;
}

void board_frame_end(int, int, int w, int)
{
    if (g_drm < 0 || w <= 0)
        return;
    const int back = 1 - g_front;
    drm_mode_crtc_page_flip f;
    memset(&f, 0, sizeof f);
    f.crtc_id = g_crtc;
    f.fb_id   = g_buf[back].fb;
    f.flags   = DRM_MODE_PAGE_FLIP_EVENT;
    if (xioctl(g_drm, DRM_IOCTL_MODE_PAGE_FLIP, &f) == 0)
    {
        g_flip_pending = true;
        g_front        = back;
        if (g_drawn < 2)
            ++g_drawn;
    }
    else
    {
        // Not flipped (the VT was switched away, say): what was drawn is not
        // on screen, so the next frame is drawn whole.
        g_drawn = 0;
    }
}

bool board_poll(Event& e)
{
    if (g_term)
    {
        g_term = 0;
        Event q;
        q.kind = Event::Quit;
        g_events.push_back(q);
    }
    for (Device& d : g_devs)
        read_device(d);
    read_drm();
    if (g_wake >= 0)
    {
        uint64_t n;
        ssize_t  r = read(g_wake, &n, sizeof n);
        (void)r;
    }
    if (g_events.empty())
        return false;
    e = g_events.front();
    g_events.pop_front();
    return true;
}

void board_wait(double seconds)
{
    std::vector<pollfd> fds;
    for (const Device& d : g_devs)
        fds.push_back({ d.fd, POLLIN, 0 });
    if (g_drm >= 0)
        fds.push_back({ g_drm, POLLIN, 0 });
    if (g_wake >= 0)
        fds.push_back({ g_wake, POLLIN, 0 });
    const int ms = seconds < 0.0 ? -1 : (int)(seconds * 1000.0 + 0.999);
    poll(fds.data(), (nfds_t)fds.size(), ms);
}

void board_wake()
{
    if (g_wake >= 0)
    {
        const uint64_t one = 1;
        ssize_t        r   = write(g_wake, &one, sizeof one);
        (void)r;
    }
}

void board_end()
{
    if (g_drm >= 0 && g_have_saved)
    {
        // The screen as it was found: the console's own picture.
        drm_mode_crtc s = g_saved_crtc;
        s.set_connectors_ptr = (uint64_t)(uintptr_t)&g_connector;
        s.count_connectors   = 1;
        xioctl(g_drm, DRM_IOCTL_MODE_SETCRTC, &s);
    }
    if (g_tty >= 0)
    {
        ioctl(g_tty, KDSETMODE, KD_TEXT);
        close(g_tty);
    }
    for (Device& d : g_devs)
        close(d.fd);
    g_devs.clear();
}

} // namespace

int main(int argc, char** argv)
{
    dil::embedded::Board b;
    b.begin       = &board_begin;
    b.frame_begin = &board_frame_begin;
    b.frame_end   = &board_frame_end;
    b.poll        = &board_poll;
    b.now         = &board_now;
    b.wait        = &board_wait;
    b.wake        = &board_wake;
    b.end         = &board_end;
    return dil::embedded::run(b, argc, argv);
}

#endif // __linux__
