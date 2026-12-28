// DIL platform support: the X11 backend -- the fallback where there is no
// Wayland (a plain X11 session, XWayland, a nested Xephyr).
//
// Xlib through dlopen (dil_dl_x11.h), so a machine without libX11 still starts the app. What it speaks:
//
//   the window                _NET_WM_* hints, WM_DELETE_WINDOW and _NET_WM_PING, _NET_WM_STATE for
//                             maximise / full screen / minimised, WM_NORMAL_HINTS' minimum size, WM_CLASS
//   the keyboard              xkbcommon: the server's keymap through xkbcommon-x11 when it is there, else the
//                             default; the modifier state of each event; detectable auto-repeat
//   the pointer               core buttons 1-3, 4-7 as wheel notches, 8 as Back
//   the scale                 Xft.dpi / 96
//   EGL on the X window       desktop GL 3.3 core, or GLES 3
//
// XInput2 smooth scroll and touch, XIM, and the clipboard follow in stages L8 and L9.

#include "dil/support/linux/dil_desktop_linux.h"
#include "dil/runtime/dil_local_path.h"

#include "dil/support/dil_desktop.h"
#include "dil/support/dil_desktop_windows.h"
#include "dil/runtime/dil.h"
#include "dil/runtime/dil_log.h"
#include "dil/runtime/dil_screen.h"
#include "dil/support/linux/dil_dl_libs.h"
#include "dil/support/linux/dil_dl_x11.h"
#include "dil/support/linux/dil_egl.h"

#include <dlfcn.h>
#include <poll.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

#define LOGE(...) dil::log_error("x11", __VA_ARGS__)
#define LOGI(...) dil::log_info("x11", __VA_ARGS__)

namespace dil {
namespace desktop {
namespace lx {

namespace {

// DIL_FORCE_SCALE=1.25 (tests): the scale the desktop would have said.
double forced_scale()
{
    const char* v = getenv("DIL_FORCE_SCALE");
    if (!v || !*v)
        return 0.0;
    const double d = atof(v);
    return d >= 0.5 && d <= 8.0 ? d : 0.0;
}

// XRandR: the few structs and calls the screens need,
// declared here as libXrandr.so.2 lays them out, and loaded by dlopen -- no
// Xrandr.h needed to build, and a machine without the library has one screen.
typedef XID DilRROutput;
typedef XID DilRRCrtc;
typedef XID DilRRMode;
struct DilXRRModeInfo
{
    DilRRMode     id;
    unsigned int  width, height;
    unsigned long dotClock;
    unsigned int  hSyncStart, hSyncEnd, hTotal, hSkew, vSyncStart, vSyncEnd, vTotal;
    char*         name;
    unsigned int  nameLength;
    unsigned long modeFlags;
};
struct DilXRRScreenResources
{
    Time            timestamp, configTimestamp;
    int             ncrtc;
    DilRRCrtc*      crtcs;
    int             noutput;
    DilRROutput*    outputs;
    int             nmode;
    DilXRRModeInfo* modes;
};
struct DilXRROutputInfo
{
    Time           timestamp;
    DilRRCrtc      crtc;
    char*          name;
    int            nameLen;
    unsigned long  mm_width, mm_height;
    unsigned short connection, subpixel_order;
    int            ncrtc;
    DilRRCrtc*     crtcs;
    int            nclone;
    DilRROutput*   clones;
    int            nmode, npreferred;
    DilRRMode*     modes;
};
struct DilXRRCrtcInfo
{
    Time           timestamp;
    int            x, y;
    unsigned int   width, height;
    DilRRMode      mode;
    unsigned short rotation;
    int            noutput;
    DilRROutput*   outputs;
    unsigned short rotations;
    int            npossible;
    DilRROutput*   possible;
};

struct Xrandr
{
    bool ok = false;
    Bool (*QueryExtension)(::Display*, int*, int*) = nullptr;
    DilXRRScreenResources* (*GetScreenResourcesCurrent)(::Display*, ::Window) = nullptr;
    void (*FreeScreenResources)(DilXRRScreenResources*) = nullptr;
    DilXRROutputInfo* (*GetOutputInfo)(::Display*, DilXRRScreenResources*, DilRROutput) = nullptr;
    void (*FreeOutputInfo)(DilXRROutputInfo*) = nullptr;
    DilXRRCrtcInfo* (*GetCrtcInfo)(::Display*, DilXRRScreenResources*, DilRRCrtc) = nullptr;
    void (*FreeCrtcInfo)(DilXRRCrtcInfo*) = nullptr;
    DilRROutput (*GetOutputPrimary)(::Display*, ::Window) = nullptr;
    int (*GetOutputProperty)(::Display*, DilRROutput, Atom, long, long, Bool, Bool, Atom, Atom*, int*,
                             unsigned long*, unsigned long*, unsigned char**) = nullptr;
    void (*SelectInput)(::Display*, ::Window, int) = nullptr;

    static const Xrandr& get()
    {
        static const Xrandr x = [] {
            Xrandr r;
            void* lib = dlopen("libXrandr.so.2", RTLD_NOW | RTLD_LOCAL);
            if (!lib)
                return r;
            auto sym = [&](const char* n) { return dlsym(lib, n); };
            r.QueryExtension            = (decltype(r.QueryExtension))sym("XRRQueryExtension");
            r.GetScreenResourcesCurrent = (decltype(r.GetScreenResourcesCurrent))sym("XRRGetScreenResourcesCurrent");
            r.FreeScreenResources       = (decltype(r.FreeScreenResources))sym("XRRFreeScreenResources");
            r.GetOutputInfo             = (decltype(r.GetOutputInfo))sym("XRRGetOutputInfo");
            r.FreeOutputInfo            = (decltype(r.FreeOutputInfo))sym("XRRFreeOutputInfo");
            r.GetCrtcInfo               = (decltype(r.GetCrtcInfo))sym("XRRGetCrtcInfo");
            r.FreeCrtcInfo              = (decltype(r.FreeCrtcInfo))sym("XRRFreeCrtcInfo");
            r.GetOutputPrimary          = (decltype(r.GetOutputPrimary))sym("XRRGetOutputPrimary");
            r.GetOutputProperty         = (decltype(r.GetOutputProperty))sym("XRRGetOutputProperty");
            r.SelectInput               = (decltype(r.SelectInput))sym("XRRSelectInput");
            r.ok = r.QueryExtension && r.GetScreenResourcesCurrent && r.FreeScreenResources && r.GetOutputInfo &&
                   r.FreeOutputInfo && r.GetCrtcInfo && r.FreeCrtcInfo && r.GetOutputPrimary &&
                   r.GetOutputProperty && r.SelectInput;
            return r;
        }();
        return x;
    }
};

// EDID 1.3: the manufacturer's PNP id, the display-name and serial descriptors
// (else the serial number field).
void parse_edid(const unsigned char* e, size_t n, dil::screen::Info& s)
{
    if (n < 128)
        return;
    const unsigned v = ((unsigned)e[8] << 8) | e[9];
    const char maker[4] = { (char)('A' - 1 + ((v >> 10) & 31)), (char)('A' - 1 + ((v >> 5) & 31)),
                            (char)('A' - 1 + (v & 31)), 0 };
    s.manufacturer = maker;
    for (int d = 54; d + 18 <= 126; d += 18)
    {
        if (e[d] || e[d + 1] || e[d + 2])
            continue;
        std::string t;
        for (int i = d + 5; i < d + 18 && e[i] != 0x0A && e[i]; ++i)
            t += (char)e[i];
        while (!t.empty() && t.back() == ' ')
            t.pop_back();
        if (e[d + 3] == 0xFC)
            s.model = t;
        else if (e[d + 3] == 0xFF)
            s.serial_number = t;
    }
    if (s.serial_number.empty())
    {
        const uint32_t sn = (uint32_t)e[12] | ((uint32_t)e[13] << 8) | ((uint32_t)e[14] << 16) | ((uint32_t)e[15] << 24);
        if (sn)
            s.serial_number = std::to_string(sn);
    }
}

} // namespace

class X11Display final : public Display
{
public:
    ~X11Display() override { shutdown(); }

    const char* name() const override { return "x11"; }
    bool        open(const WindowSpec& spec) override;
    Window&     window() override { return win_; }
    void        show_cursor(Window& w, int dil_shape) override;
    int         fd() override { return fd_; }
    bool        prepare() override;
    void        dispatch(bool readable) override;
    void        cancel_prepare() override {}
    int         repeat_timeout_ms() override { return -1; }   // the server repeats
    void        repeat_tick() override {}
    void        set_title(const std::string& title) override;
    void        set_fullscreen(bool on) override
    {
        if (mapped_)
        {
            state_message(atoms_.fullscreen, 0, on);
            return;
        }
        // Before mapping, the state is a property: the window manager would not hear a message.
        if (on)
            x_->XChangeProperty(dpy_, xwin_, atoms_.net_wm_state, XA_ATOM, 32, PropModeReplace,
                                (unsigned char*)&atoms_.fullscreen, 1);
        else
            x_->XDeleteProperty(dpy_, xwin_, atoms_.net_wm_state);
    }
    void        place(int x, int y) override;
    void        set_maximised(bool on) override { state_message(atoms_.max_h, atoms_.max_v, on); }
    void        minimise() override { x_->XIconifyWindow(dpy_, xwin_, x_->XDefaultScreen(dpy_)); x_->XFlush(dpy_); }
    void        set_size_limits(int min_w, int min_h, int max_w, int max_h) override;
    void        show() override
    {
        if (!mapped_)
        {
            mapped_ = true;
            x_->XMapWindow(dpy_, xwin_);
            x_->XFlush(dpy_);
        }
    }
    void        hide() override
    {
        if (mapped_)
        {
            mapped_ = false;
            x_->XUnmapWindow(dpy_, xwin_);   // ICCCM: the window manager withdraws it
            x_->XFlush(dpy_);
        }
    }
    bool        shows() override { return mapped_; }
    bool        make_current() override { return egl_.make_current(esurface_); }
    void        release_current() override
    {
        if (!egl_.make_current(nullptr))
            egl_.make_current(esurface_);
    }
    bool        renew_context() override
    {
        if (!egl_.renew() || !egl_.make_current(esurface_))
            return false;
        egl_.set_swap_interval(1);
        return true;
    }
    bool        swap() override { return egl_.swap(esurface_); }
    int         buffer_age() override { return egl_.buffer_age(esurface_); }
    double      refresh_period() override { return refresh_hz_ >= 10.0 && refresh_hz_ <= 1000.0 ? 1.0 / refresh_hz_ : 0.0; }
    void        set_damage(const int* r) override { egl_.set_damage(esurface_, r); }
    bool        swap_damage(const int* r) override { return egl_.swap_damage(esurface_, r); }
    bool        native_handles(NativeHandles& h) override
    {
        h.kind    = 2;
        h.display = dpy_;
        h.window  = (unsigned long)xwin_;
        return dpy_ && xwin_;
    }
    // Not while minimised (_NET_WM_STATE_HIDDEN): nobody sees the frame, and unlike Wayland nothing here
    // holds a frame back -- an animation went on being built and drawn at the display's rate for as long
    // as the window was down. What it owes is drawn when the state changes back (read_wm_state()).
    bool        can_draw() override { return win_.configured && esurface_ && !win_.suspended; }
    void        set_keep_awake(bool) override {}
    std::string clipboard_text() override;
    void        set_clipboard_text(const std::string& text) override;
    std::vector<std::string> clipboard_types() override;
    bool clipboard_read(const std::string& mime, std::string& out) override;
    void clipboard_put(const std::vector<std::pair<std::string, std::string>>& items) override;
    void*       gl_proc(const char* n) override { return egl::get_proc(n); }
    std::string portal_parent() override
    {
        char buf[32];
        snprintf(buf, sizeof buf, "x11:%lx", (unsigned long)xwin_);
        return buf;
    }
    void        raise(const std::string&) override;

    std::unique_ptr<Child> create_child(const ChildSpec& spec) override;
    // Popups in windows of their own (2026-10-27): override-redirect windows, placed by us, never focused --
    // their keys arrive in the window they were opened from. Opaque: a window that could show its shadow
    // through needs an ARGB visual EGL's config does not promise.
    bool popups() override;
    bool popups_see_through() override { return false; }
    std::unique_ptr<Child> create_popup(const host::PopupSpec& spec) override;
    void place_popup(Child& c, const host::PopupSpec& spec) override;
    bool work_area(Child* owner, const dil::Rect* at, dil::Rect& out) override;
    ::Window owner_xw(Child* owner) const;
    struct X11Child;
    X11Child* child_for(::Window w);
    bool      is_popup_window(::Window w);
    void      child_managed(::Window w);
    void      note_position(::Window w);
    Window*   window_of(::Window w);

    // An Automatic drag of ours going out: see the XDND source below.
    bool drag_out_start(const dil::DragOut& out);

    // The screens there are: see below.
    void read_screens();
    void screens_check(bool changed);
    int  screen_index_of(::Window w);
    void move_to_screen(::Window w, int i);
    ::Window window_for(const dil::WindowState* w);
    struct Rect4 { int x, y, w, h; };
    std::vector<Rect4> screen_px_;            // each screen, in X pixels, as set_screens() was told
    std::vector<std::pair<::Window, int>> seen_on_;
    int rr_event_ = -1;                       // RRScreenChangeNotify's event type

private:
    friend struct X11Child;
    void shutdown();
    void handle(XEvent& ev);
    void read_wm_state(Window* W, ::Window xw);
    void state_message(Atom a, Atom b, bool add);
    void apply_modifier_state(unsigned state);
    void send_key(unsigned keycode, bool down, bool repeat, Window* W);
    void selection_request(const XSelectionRequestEvent& r);
    int  size_changed(Window& W, int w, int h);

    // A selection's answer bigger than one request may carry goes by INCR
    // (ICCCM 2.7.2): the property says INCR, and each time the requestor deletes
    // it the next piece is put there, then an empty one to end.
    struct IncrOut
    {
        ::Window    requestor = 0;
        Atom        prop = 0, type = 0;
        std::string data;
        size_t      at = 0;
        double      started = 0;
    };
    std::vector<IncrOut> incr_out_;
    size_t piece_bytes();
    void   put_answer(::Window requestor, Atom prop, Atom type, const std::string& data);
    bool   incr_deleted(const XPropertyEvent& p);

    const dl::X11* x_ = nullptr;
    ::Display*     dpy_ = nullptr;
    int            fd_  = -1;
    ::Window       xwin_ = 0;
    Cursor         cursors_[22] = {};   // by Dil.CursorShape, made on first use
    ::Window       root_ = 0;
    Colormap       cmap_ = 0;
    egl::Context   egl_;
    egl::Surface*  esurface_ = nullptr;
    bool           mapped_ = false;
    int            hint_min_w_ = 1, hint_min_h_ = 1, hint_w_ = 1, hint_h_ = 1;   // the size hints so far
    int            hint_max_w_ = 0, hint_max_h_ = 0;                             // 0: no maximum

    struct Atoms
    {
        Atom wm_protocols, wm_delete, net_wm_ping, net_wm_name, utf8, net_wm_state, fullscreen, max_h, max_v,
            hidden, net_wm_pid, wm_class, net_wm_type, type_normal, clipboard, targets, text, incr, dil_clip;
        // XDND: drags from other apps.
        Atom xdnd_aware, xdnd_enter, xdnd_position, xdnd_status, xdnd_leave, xdnd_drop, xdnd_finished,
            xdnd_selection, xdnd_copy, xdnd_move, xdnd_link, xdnd_type_list, uri_list, text_plain_utf8, text_plain, dil_dnd;
    } atoms_ = {};

    // The XDND drag over the main window, if one is.
    ::Window  dnd_source_ = 0;
    long      dnd_version_ = 0;
    Atom      dnd_type_ = 0;        // what a drop would ask for: uri-list or text
    bool      dnd_entered_ = false;  // external_drag_enter() said, at the first position
    bool      dnd_dropping_ = false; // XdndDrop taken, its data not come yet
    Atom      dnd_asked_ = 0;        // the action the source's last position asked for
    dil::Vec2 dnd_at_{ 0.0f, 0.0f };
    ::Window  dnd_window_ = 0;      // ours it is over: the main window or a Window element's (H7)
    void dnd_message(const XClientMessageEvent& m);
    void dnd_status(bool take);
    void dnd_keys();
    long dnd_action_atom();
    void dnd_selection(const XSelectionEvent& s);
    // The Window element's a window of ours shows, null for the main window.
    const dil::WindowState* state_of(::Window w);

    // The XDND source: our drag, while it is out.
    struct Out
    {
        bool              on = false;
        std::vector<Atom> types;
        void (*ended)(bool dropped) = nullptr;
        ::Window          target = 0;      // the XdndAware window under the pointer
        long              version = 0;
        bool              ours = false;    // ...is one of ours: no XDND, straight to external_drag_*
        bool              entered = false; // external_drag_enter() said, for one of ours
        bool              accepted = false;
        bool              waiting = false; // an XdndPosition not yet answered
        bool              pending = false; // ...and a newer one to send when it is
        int               rx = 0, ry = 0;
        Time              time = CurrentTime;
    } out_;
    std::vector<std::pair<Atom, std::string>> dnd_items_;   // what XdndSelection gives, by target
    bool     out_event(XEvent& ev);
    ::Window xdnd_target(int rx, int ry, long& version);
    void     out_send(::Window to, Atom type, long l1, long l2, long l3, long l4);
    void     out_motion(int rx, int ry, Time t);
    void     out_position();
    void     out_leave();
    void     out_release(int rx, int ry, Time t);
    void     out_finish(bool dropped);

    Window       win_;
    WindowSpec   spec_;
    float        scale_ = 1.0f;
    double       refresh_hz_ = 0.0;   // the screens', from RandR (0: not known, or not the same on all)
    Keyboard     kbd_;
    std::vector<unsigned> down_;   // keycodes held, to tell a repeat from a press
    std::vector<X11Child*> children_;
    // XInput 2.2: smooth scrolling and touch.
    int  xi_opcode_ = -1;
    struct ScrollAxis
    {
        int    device, number;
        bool   vertical;
        double increment, last;
        bool   have_last;
    };
    std::vector<ScrollAxis> scroll_axes_;
    void setup_xi2();
    void select_xi2(::Window w);
    void handle_xi2(XGenericEventCookie& c);
    std::string  clip_text_;       // the clipboard, while we own it
    std::vector<std::pair<Atom, std::string>> clip_items_;   // ...beyond text (C5): each target's bytes
    bool convert_clipboard(Atom target, std::string& out, Atom* type = nullptr);
    bool         clip_owner_ = false;
    bool         clip_arrived_ = false;
    std::string  clip_in_;
};

//-----------------------------------------------------------------------------

// The display that carries Automatic drags out: the one whose main window is up.
namespace {
X11Display* g_x11 = nullptr;
bool x11_drag_out(const dil::DragOut& out) { return g_x11 && g_x11->drag_out_start(out); }
} // namespace

bool X11Display::open(const WindowSpec& spec)
{
    spec_ = spec;
    const dl::X11& x = dl::X11::get();
    if (!x.ok)
        return false;
    x_ = &x;
    // Keep Xlib quiet about errors it would otherwise end the process on (a window destroyed under us).
    x_->XSetErrorHandler([](::Display*, XErrorEvent* e) -> int {
        dil::log_info("x11", "X error %d (request %d.%d)", (int)e->error_code, (int)e->request_code, (int)e->minor_code);
        return 0;
    });
    dpy_ = x_->XOpenDisplay(nullptr);
    if (!dpy_)
    {
        LOGI("cannot open the X display (DISPLAY=%s)", getenv("DISPLAY") ? getenv("DISPLAY") : "");
        return false;
    }
    fd_   = x_->XConnectionNumber(dpy_);
    root_ = x_->XRootWindow(dpy_, x_->XDefaultScreen(dpy_));

    auto atom = [&](const char* n) { return x_->XInternAtom(dpy_, n, False); };
    atoms_.wm_protocols = atom("WM_PROTOCOLS");
    atoms_.wm_delete    = atom("WM_DELETE_WINDOW");
    atoms_.net_wm_ping  = atom("_NET_WM_PING");
    atoms_.net_wm_name  = atom("_NET_WM_NAME");
    atoms_.utf8         = atom("UTF8_STRING");
    atoms_.net_wm_state = atom("_NET_WM_STATE");
    atoms_.fullscreen   = atom("_NET_WM_STATE_FULLSCREEN");
    atoms_.max_h        = atom("_NET_WM_STATE_MAXIMIZED_HORZ");
    atoms_.max_v        = atom("_NET_WM_STATE_MAXIMIZED_VERT");
    atoms_.hidden       = atom("_NET_WM_STATE_HIDDEN");
    atoms_.net_wm_pid   = atom("_NET_WM_PID");
    atoms_.net_wm_type  = atom("_NET_WM_WINDOW_TYPE");
    atoms_.type_normal  = atom("_NET_WM_WINDOW_TYPE_NORMAL");
    atoms_.clipboard    = atom("CLIPBOARD");
    atoms_.targets      = atom("TARGETS");
    atoms_.text         = atom("TEXT");
    atoms_.incr         = atom("INCR");
    atoms_.dil_clip     = atom("DIL_CLIPBOARD");
    atoms_.xdnd_aware      = atom("XdndAware");
    atoms_.xdnd_enter      = atom("XdndEnter");
    atoms_.xdnd_position   = atom("XdndPosition");
    atoms_.xdnd_status     = atom("XdndStatus");
    atoms_.xdnd_leave      = atom("XdndLeave");
    atoms_.xdnd_drop       = atom("XdndDrop");
    atoms_.xdnd_finished   = atom("XdndFinished");
    atoms_.xdnd_selection  = atom("XdndSelection");
    atoms_.xdnd_copy       = atom("XdndActionCopy");
    atoms_.xdnd_move       = atom("XdndActionMove");
    atoms_.xdnd_link       = atom("XdndActionLink");
    atoms_.xdnd_type_list  = atom("XdndTypeList");
    atoms_.uri_list        = atom("text/uri-list");
    atoms_.text_plain_utf8 = atom("text/plain;charset=utf-8");
    atoms_.text_plain      = atom("text/plain");
    atoms_.dil_dnd         = atom("DIL_DND");

    // Xft.dpi / 96 is the scale a desktop publishes; 96 when it publishes none.
    double dpi = 96.0;
    if (const char* rm = x_->XResourceManagerString(dpy_))
    {
        x_->XrmInitialize();
        XrmDatabase db = x_->XrmGetStringDatabase(rm);
        if (db)
        {
            char*    type = nullptr;
            XrmValue val;
            if (x_->XrmGetResource(db, "Xft.dpi", "Xft.Dpi", &type, &val) && val.addr)
            {
                const double d = atof(val.addr);
                if (d >= 48.0 && d <= 768.0)
                    dpi = d;
            }
            x_->XrmDestroyDatabase(db);
        }
    }
    scale_ = (float)(dpi / 96.0);
    if (const double f = forced_scale())
        scale_ = (float)f;
    win_.scale = scale_;

    // EGL first: its config names the visual the window must have.
    if (!egl_.create(egl::Platform::X11, dpy_))
        return false;
    XVisualInfo tmpl{};
    tmpl.visualid = (VisualID)egl_.native_visual();
    int n = 0;
    XVisualInfo* vi = x_->XGetVisualInfo(dpy_, VisualIDMask, &tmpl, &n);
    if (!vi || n < 1)
    {
        LOGE("no X visual for the EGL config (id %u)", (unsigned)egl_.native_visual());
        return false;
    }
    cmap_ = x_->XCreateColormap(dpy_, root_, vi->visual, AllocNone);

    const int w_px = std::max(1, (int)(spec.width * scale_ + 0.5f)), h_px = std::max(1, (int)(spec.height * scale_ + 0.5f));
    XSetWindowAttributes a{};
    a.colormap     = cmap_;
    a.border_pixel = 0;
    a.event_mask   = ExposureMask | StructureNotifyMask | KeyPressMask | KeyReleaseMask | ButtonPressMask |
                     ButtonReleaseMask | PointerMotionMask | EnterWindowMask | LeaveWindowMask | FocusChangeMask |
                     PropertyChangeMask;
    xwin_ = x_->XCreateWindow(dpy_, root_, 0, 0, (unsigned)w_px, (unsigned)h_px, 0, vi->depth, InputOutput, vi->visual,
                              CWColormap | CWBorderPixel | CWEventMask, &a);
    x_->XFree(vi);
    if (!xwin_)
        return false;

    set_title(spec.title);
    Atom protos[] = { atoms_.wm_delete, atoms_.net_wm_ping };
    x_->XSetWMProtocols(dpy_, xwin_, protos, 2);
    long pid = (long)getpid();
    x_->XChangeProperty(dpy_, xwin_, atoms_.net_wm_pid, XA_CARDINAL, 32, PropModeReplace, (unsigned char*)&pid, 1);
    x_->XChangeProperty(dpy_, xwin_, atoms_.net_wm_type, XA_ATOM, 32, PropModeReplace, (unsigned char*)&atoms_.type_normal, 1);
    // XDND 5: files and text dragged in from other apps, onto a DropArea; and
    // ours dragged out to them.
    {
        const Atom version = 5;
        x_->XChangeProperty(dpy_, xwin_, atoms_.xdnd_aware, XA_ATOM, 32, PropModeReplace, (unsigned char*)&version, 1);
    }
    g_x11 = this;
    dil::set_drag_out_host(&x11_drag_out);
    read_screens();
    if (XClassHint* ch = x_->XAllocClassHint())
    {
        std::string cls = spec.app_id;
        ch->res_name  = const_cast<char*>(cls.c_str());
        ch->res_class = const_cast<char*>(cls.c_str());
        x_->XSetClassHint(dpy_, xwin_, ch);
        x_->XFree(ch);
    }
    if (XSizeHints* sh = x_->XAllocSizeHints())
    {
        sh->flags = PMinSize | PSize;
        sh->min_width  = std::max(1, (int)(spec.min_w * scale_ + 0.5f));
        sh->min_height = std::max(1, (int)(spec.min_h * scale_ + 0.5f));
        sh->width  = w_px;
        sh->height = h_px;
        hint_min_w_ = sh->min_width;
        hint_min_h_ = sh->min_height;
        hint_w_     = w_px;
        hint_h_     = h_px;
        x_->XSetWMNormalHints(dpy_, xwin_, sh);
        x_->XFree(sh);
    }
    if (spec.maximised)
    {
        // Before mapping, the state is a property.
        Atom st[] = { atoms_.max_h, atoms_.max_v };
        x_->XChangeProperty(dpy_, xwin_, atoms_.net_wm_state, XA_ATOM, 32, PropModeReplace, (unsigned char*)st, 2);
    }

    // The keyboard: the server's keymap through xkbcommon-x11, else the default one.
    bool keymap = false;
    const dl::X11Xcb& xc = dl::X11Xcb::get();
    if (xc.ok)
        keymap = kbd_.set_x11_keymap(xc.XGetXCBConnection(dpy_));
    if (!keymap)
        keymap = kbd_.set_default_keymap();
    if (!keymap)
        LOGE("no keyboard map: key events will not be named");
    {
        Bool supported = False;
        x_->XkbSetDetectableAutoRepeat(dpy_, True, &supported);
    }
    setup_xi2();

    esurface_ = egl_.create_window(&xwin_);
    if (!esurface_)
        return false;
    egl_.make_current(esurface_);
    egl_.set_swap_interval(1);

    win_.fb_w = w_px;
    win_.fb_h = h_px;
    win_.logical_w = spec.width;
    win_.logical_h = spec.height;
    win_.configured = true;
    win_.wants_frame = true;
    win_.active = true;
    if (!spec.hidden)
        show();
    LOGI("scale %.2f (Xft.dpi %.0f), window %dx%d px", (double)scale_, dpi, w_px, h_px);
    return true;
}

// _NET_ACTIVE_WINDOW: the window manager decides whether to honour it (a second launch is a user action, and
// the message says so with source 1 -- a normal application).
void X11Display::raise(const std::string&)
{
    XEvent e{};
    e.xclient.type         = ClientMessage;
    e.xclient.window       = xwin_;
    e.xclient.message_type = x_->XInternAtom(dpy_, "_NET_ACTIVE_WINDOW", False);
    e.xclient.format       = 32;
    e.xclient.data.l[0]    = 1;
    e.xclient.data.l[1]    = 0;   // CurrentTime
    x_->XSendEvent(dpy_, root_, False, SubstructureNotifyMask | SubstructureRedirectMask, &e);
    x_->XFlush(dpy_);
}

void X11Display::set_title(const std::string& title)
{
    if (!dpy_)
        return;
    x_->XStoreName(dpy_, xwin_, title.c_str());
    x_->XChangeProperty(dpy_, xwin_, atoms_.net_wm_name, atoms_.utf8, 8, PropModeReplace, (const unsigned char*)title.c_str(),
                        (int)title.size());
}

void X11Display::state_message(Atom a, Atom b, bool add)
{
    XEvent e{};
    e.xclient.type         = ClientMessage;
    e.xclient.window       = xwin_;
    e.xclient.message_type = atoms_.net_wm_state;
    e.xclient.format       = 32;
    e.xclient.data.l[0]    = add ? 1 : 0;   // _NET_WM_STATE_ADD / REMOVE
    e.xclient.data.l[1]    = (long)a;
    e.xclient.data.l[2]    = (long)b;
    e.xclient.data.l[3]    = 1;   // from an application
    x_->XSendEvent(dpy_, root_, False, SubstructureNotifyMask | SubstructureRedirectMask, &e);
    x_->XFlush(dpy_);
}

void X11Display::read_wm_state(Window* Wp, ::Window xw)
{
    Atom           type;
    int            fmt;
    unsigned long  n, left;
    unsigned char* data = nullptr;
    bool max_h = false, max_v = false, full = false, hidden = false;
    if (x_->XGetWindowProperty(dpy_, xw, atoms_.net_wm_state, 0, 32, False, XA_ATOM, &type, &fmt, &n, &left, &data) ==
            Success &&
        data)
    {
        const Atom* a = (const Atom*)data;
        for (unsigned long i = 0; i < n; ++i)
        {
            max_h  = max_h || a[i] == atoms_.max_h;
            max_v  = max_v || a[i] == atoms_.max_v;
            full   = full || a[i] == atoms_.fullscreen;
            hidden = hidden || a[i] == atoms_.hidden;
        }
        x_->XFree(data);
    }
    Wp->maximised  = max_h && max_v;
    Wp->fullscreen = full;
    const bool was  = Wp->suspended;
    Wp->suspended  = hidden;
    // Back up: the frame it was owed while it was down (can_draw()), whether or not the server
    // also sends an Expose for it.
    if (was && !hidden)
        Wp->wants_frame = Wp->uncovered = true;
    if (hidden != was)
        dil::desktop::set_lifecycle(hidden ? dil::app::State::Suspended
                                           : (Wp->active ? dil::app::State::Active : dil::app::State::Inactive));
}

//-----------------------------------------------------------------------------
// Events
//-----------------------------------------------------------------------------

bool X11Display::prepare()
{
    x_->XFlush(dpy_);
    return x_->XPending(dpy_) == 0 && !win_.wants_frame;
}

void X11Display::dispatch(bool)
{
    while (x_->XPending(dpy_) > 0)
    {
        XEvent ev;
        x_->XNextEvent(dpy_, &ev);
        handle(ev);
    }
}

// The modifier bits of an event's state, into the keyboard: Shift, Control, Mod1 (Alt), Mod4 (Super) down;
// Lock and Mod2 (NumLock) locked; the group in bits 13-14. Core X modifier bits are the first eight modifiers
// of an xkbcommon keymap, in the same order.
void X11Display::apply_modifier_state(unsigned state)
{
    const unsigned locks = LockMask | Mod2Mask;
    kbd_.update_mask(state & 0xff & ~locks, 0, state & locks, (state >> 13) & 3);
}

void X11Display::send_key(unsigned keycode, bool down, bool repeat, Window* W)
{
    Keyboard::Result r;
    if (kbd_.press(keycode - 8, down, r))
        deliver_key(r, down, repeat, now_seconds(), W->session);
}

int X11Display::size_changed(Window& W, int w, int h)
{
    if (w == W.fb_w && h == W.fb_h)
        return 0;
    W.fb_w      = std::max(1, w);
    W.fb_h      = std::max(1, h);
    W.logical_w = std::max(1, (int)((float)w / scale_ + 0.5f));
    W.logical_h = std::max(1, (int)((float)h / scale_ + 0.5f));
    W.resized   = true;
    W.wants_frame = true;
    return 1;
}

// Before it is mapped: opens at x, y, with the size hints it has so far.
void X11Display::place(int x, int y)
{
    if (mapped_)
        return;
    x_->XMoveWindow(dpy_, xwin_, x, y);
    if (XSizeHints* sh = x_->XAllocSizeHints())
    {
        // USPosition: asked for, so the window manager does not place it elsewhere.
        sh->flags      = PMinSize | PSize | USPosition;
        sh->min_width  = hint_min_w_;
        sh->min_height = hint_min_h_;
        sh->width      = hint_w_;
        sh->height     = hint_h_;
        sh->x          = x;
        sh->y          = y;
        if (hint_max_w_ > 0)
        {
            sh->flags     |= PMaxSize;
            sh->max_width  = hint_max_w_;
            sh->max_height = hint_max_h_;
        }
        x_->XSetWMNormalHints(dpy_, xwin_, sh);
        x_->XFree(sh);
    }
}

// The normal hints the window was opened with, now with ApplicationWindow's limits in them; a window
// already outside them is resized into them, since a window manager only stops the user's drags.
void X11Display::set_size_limits(int min_w, int min_h, int max_w, int max_h)
{
    if (!dpy_ || !xwin_)
        return;
    XSizeHints* sh = x_->XAllocSizeHints();
    if (!sh)
        return;
    sh->flags      = PMinSize;
    sh->min_width  = std::max(1, (int)(min_w * scale_ + 0.5f));
    sh->min_height = std::max(1, (int)(min_h * scale_ + 0.5f));
    if (max_w > 0 || max_h > 0)
    {
        // X has no "no limit" for one side of PMaxSize: the protocol's largest size stands in.
        sh->flags     |= PMaxSize;
        sh->max_width  = max_w > 0 ? std::max(sh->min_width, (int)(max_w * scale_ + 0.5f)) : 32767;
        sh->max_height = max_h > 0 ? std::max(sh->min_height, (int)(max_h * scale_ + 0.5f)) : 32767;
    }
    x_->XSetWMNormalHints(dpy_, xwin_, sh);
    hint_min_w_ = sh->min_width;
    hint_min_h_ = sh->min_height;
    hint_max_w_ = (sh->flags & PMaxSize) ? sh->max_width : 0;
    hint_max_h_ = (sh->flags & PMaxSize) ? sh->max_height : 0;
    int w = win_.fb_w, h = win_.fb_h;
    if (w > 0 && h > 0)
    {
        w = std::max(w, sh->min_width);
        h = std::max(h, sh->min_height);
        if (sh->flags & PMaxSize)
        {
            w = std::min(w, sh->max_width);
            h = std::min(h, sh->max_height);
        }
        if (w != win_.fb_w || h != win_.fb_h)
            x_->XResizeWindow(dpy_, xwin_, (unsigned)w, (unsigned)h);   // ConfigureNotify follows
    }
    x_->XFree(sh);
    x_->XFlush(dpy_);
}

void X11Display::handle(XEvent& ev)
{
    Window* W = window_of(ev.xany.window);
    if (out_.on && out_event(ev))
        return;
    if (rr_event_ >= 0 && ev.type == rr_event_)
    {
        screens_check(true);   // a monitor came, went or changed
        win_.wants_frame = true;
        return;
    }
    // Still queued for a window of ours already destroyed -- a popup closed, a Window gone: window_of()
    // would hand the main window its ConfigureNotify (resized to the popup's size), its WM_DELETE (the app
    // closed) or its input (review 2026-11-04). The selection events name a requestor, not a window of ours.
    // So does an INCR transfer's delete: on the requestor's window.
    if (ev.type == PropertyNotify && !incr_out_.empty() && incr_deleted(ev.xproperty))
        return;
    if (ev.type != GenericEvent && ev.type != SelectionRequest && ev.type != SelectionClear &&
        ev.type != SelectionNotify && ev.xany.window != xwin_ && !child_for(ev.xany.window))
        return;
    switch (ev.type)
    {
    case ConfigureNotify:
    {
        // A window of ours moved by the window manager (a synthetic ConfigureNotify): what is open over it in
        // windows of its own closes, as a native menu does -- it would be left behind.
        if (ev.xconfigure.send_event && !is_popup_window(ev.xany.window))
            host::dismiss_popup_windows();
        size_changed(*W, ev.xconfigure.width, ev.xconfigure.height);
        note_position(ev.xany.window);
        screens_check(false);   // on another screen now?
        break;
    }

    case Expose:
        if (ev.xexpose.count == 0)
            W->wants_frame = W->uncovered = true;
        break;

    case ClientMessage:
        if ((ev.xclient.window == xwin_ || child_for(ev.xclient.window)) &&
            (ev.xclient.message_type == atoms_.xdnd_enter || ev.xclient.message_type == atoms_.xdnd_position ||
             ev.xclient.message_type == atoms_.xdnd_leave || ev.xclient.message_type == atoms_.xdnd_drop))
        {
            dnd_message(ev.xclient);
            W->wants_frame = true;
        }
        else if (ev.xclient.message_type == atoms_.wm_protocols)
        {
            const Atom a = (Atom)ev.xclient.data.l[0];
            if (a == atoms_.wm_delete)
            {
                W->close_requested = true;
                W->wants_frame     = true;   // a window of a Window element hears it in its next frame
            }
            else if (a == atoms_.net_wm_ping)
            {
                // The window manager asks whether we are alive: send it back to the root.
                XEvent reply       = ev;
                reply.xclient.window = root_;
                x_->XSendEvent(dpy_, root_, False, SubstructureNotifyMask | SubstructureRedirectMask, &reply);
            }
        }
        break;

    case PropertyNotify:
        if (ev.xproperty.atom == x_->XInternAtom(dpy_, "_NET_FRAME_EXTENTS", False))
            child_managed(ev.xany.window);   // the window manager has it: what was asked of it before is asked again
        // Not for a window of ours already destroyed (window_of() would hand back the main one).
        if (ev.xproperty.atom == atoms_.net_wm_state && (ev.xany.window == xwin_ || child_for(ev.xany.window)))
        {
            read_wm_state(W, ev.xany.window);
            W->wants_frame = true;
        }
        break;

    case FocusIn:
        if (ev.xfocus.mode == NotifyGrab || ev.xfocus.mode == NotifyUngrab)
            break;
        W->active = true;
        dil::desktop::set_lifecycle(W->suspended ? dil::app::State::Suspended : dil::app::State::Active);
        W->wants_frame = true;
        break;

    case FocusOut:
        if (ev.xfocus.mode == NotifyGrab || ev.xfocus.mode == NotifyUngrab)
            break;
        W->active = false;
        dil::desktop::set_lifecycle(dil::app::State::Inactive);
        dil::input::cancel(now_seconds());
        W->held = 0;
        W->in.changes.clear();
        down_.clear();
        W->wants_frame = true;
        break;

    case MapNotify:
        if (W->suspended)
            read_wm_state(W, ev.xany.window);
        W->wants_frame = W->uncovered = true;
        break;

    case KeyPress:
    case KeyRelease:
    {
        apply_modifier_state(ev.xkey.state);
        const bool down = ev.type == KeyPress;
        const unsigned kc = ev.xkey.keycode;
        auto it = std::find(down_.begin(), down_.end(), kc);
        if (down)
        {
            const bool repeat = it != down_.end();
            if (!repeat)
                down_.push_back(kc);
            send_key(kc, true, repeat, W);
        }
        else
        {
            if (it != down_.end())
                down_.erase(it);
            send_key(kc, false, false, W);
        }
        W->wants_frame = true;
        break;
    }

    case SelectionRequest:
        selection_request(ev.xselectionrequest);
        break;

    case SelectionClear:
        if (ev.xselectionclear.selection == atoms_.xdnd_selection)
        {
            dnd_items_.clear();   // another drag took it
            break;
        }
        clip_owner_ = false;
        clip_text_.clear();
        clip_items_.clear();
        break;

    case SelectionNotify:
        if (ev.xselection.selection == atoms_.xdnd_selection)
        {
            dnd_selection(ev.xselection);
            W->wants_frame = true;
        }
        else
            clip_arrived_ = true;
        break;

    case MotionNotify:
        W->in.x     = (float)ev.xmotion.x;
        W->in.y     = (float)ev.xmotion.y;
        W->in.valid = true;
        W->pointer_inside = true;
        W->wants_frame = true;
        break;

    case EnterNotify:
        W->pointer_inside = true;
        W->in.x     = (float)ev.xcrossing.x;
        W->in.y     = (float)ev.xcrossing.y;
        W->in.valid = true;
        W->wants_frame = true;
        break;

    case LeaveNotify:
        if (ev.xcrossing.mode == NotifyNormal)
        {
            W->pointer_inside = false;
            W->pointer_left   = true;
            W->wants_frame    = true;
        }
        break;

    case ButtonPress:
    case ButtonRelease:
    {
        apply_modifier_state(ev.xbutton.state);
        const bool down = ev.type == ButtonPress;
        const unsigned b = ev.xbutton.button;
        W->in.x     = (float)ev.xbutton.x;
        W->in.y     = (float)ev.xbutton.y;
        W->in.valid = true;
        if (b >= 4 && b <= 7)
        {
            if (down && scroll_axes_.empty())
            {
                if (b == 4) W->in.wheel_y += 1.0f;        // up: Windows' positive
                else if (b == 5) W->in.wheel_y -= 1.0f;
                else if (b == 6) W->in.wheel_x -= 1.0f;   // left
                else W->in.wheel_x += 1.0f;               // right
            }
        }
        else if (b == 8)
            deliver_back_button(down, now_seconds(), W->session);
        else
        {
            uint8_t btn = b == 1 ? dil::kLeftButton : b == 2 ? dil::kMiddleButton : b == 3 ? dil::kRightButton : 0;
            if (btn && W->in.changes.size() < 256)
                W->in.changes.push_back({ down, W->in.x, W->in.y, btn, kbd_.modifiers() });
        }
        W->wants_frame = true;
        break;
    }

    case GenericEvent:
        if (ev.xcookie.extension == xi_opcode_ && x_->XGetEventData(dpy_, &ev.xcookie))
        {
            handle_xi2(ev.xcookie);
            x_->XFreeEventData(dpy_, &ev.xcookie);
        }
        break;

    default:
        break;
    }
}

//-----------------------------------------------------------------------------
// XInput 2.2: smooth scrolling (scroll valuators) and touch
//-----------------------------------------------------------------------------

void X11Display::setup_xi2()
{
    const dl::Xi& xi = dl::Xi::get();
    int ev = 0, err = 0;
    if (!xi.ok || !x_->XQueryExtension(dpy_, "XInputExtension", &xi_opcode_, &ev, &err))
    {
        xi_opcode_ = -1;
        return;
    }
    int major = 2, minor = 2;
    if (xi.XIQueryVersion(dpy_, &major, &minor) != Success || major < 2 || (major == 2 && minor < 2))
    {
        xi_opcode_ = -1;
        return;
    }
    // The scroll valuators of every master pointer: a delta of `increment` is one wheel notch.
    int n = 0;
    XIDeviceInfo* info = xi.XIQueryDevice(dpy_, XIAllMasterDevices, &n);
    for (int i = 0; info && i < n; ++i)
        for (int k = 0; k < info[i].num_classes; ++k)
            if (info[i].classes[k]->type == XIScrollClass)
            {
                const XIScrollClassInfo* sc = (const XIScrollClassInfo*)info[i].classes[k];
                scroll_axes_.push_back({ info[i].deviceid, sc->number, sc->scroll_type == XIScrollTypeVertical,
                                         sc->increment != 0.0 ? sc->increment : 1.0, 0.0, false });
            }
    if (info)
        xi.XIFreeDeviceInfo(info);
    select_xi2(xwin_);
}

void X11Display::select_xi2(::Window w)
{
    if (xi_opcode_ < 0)
        return;
    unsigned char bits[XIMaskLen(XI_LASTEVENT)] = {};
    XIEventMask mask;
    mask.deviceid = XIAllMasterDevices;
    mask.mask_len = sizeof bits;
    mask.mask     = bits;
    if (!scroll_axes_.empty())
        XISetMask(bits, XI_Motion);
    XISetMask(bits, XI_TouchBegin);
    XISetMask(bits, XI_TouchUpdate);
    XISetMask(bits, XI_TouchEnd);
    XISetMask(bits, XI_Enter);
    dl::Xi::get().XISelectEvents(dpy_, w, &mask, 1);
}

void X11Display::handle_xi2(XGenericEventCookie& c)
{
    // XI_Enter and XI_Motion are selected on our windows (select_xi2()), and the
    // server then sends those as XI2 events INSTEAD of the core EnterNotify and
    // MotionNotify (dix's DeliverDeviceEvents stops once the XI2 event is
    // delivered): where the pointer is comes from here, or hover and drags only
    // moved on button events on any pointer with scroll valuators (review
    // 2026-11-04d).
    if (c.evtype == XI_Enter)
    {
        for (ScrollAxis& a : scroll_axes_)
            a.have_last = false;   // valuator positions start again
        const XIEnterEvent* en = (const XIEnterEvent*)c.data;
        if (en->event != xwin_ && !child_for(en->event))
            return;
        Window* W         = window_of(en->event);
        W->pointer_inside = true;
        W->in.x           = (float)en->event_x;
        W->in.y           = (float)en->event_y;
        W->in.valid       = true;
        W->wants_frame    = true;
        return;
    }
    const XIDeviceEvent* e = (const XIDeviceEvent*)c.data;
    if (e->event != xwin_ && !child_for(e->event))   // a window already gone, as in handle()
        return;
    Window* W = window_of(e->event);
    const double t = now_seconds();
    switch (c.evtype)
    {
    case XI_Motion:
    {
        // Emulated from a touch, it is the touch's (XI_Touch* below): the
        // mouse stays where it was, as the core path never saw those either.
        if (!(e->flags & XIPointerEmulated))
        {
            W->in.x           = (float)e->event_x;
            W->in.y           = (float)e->event_y;
            W->in.valid       = true;
            W->pointer_inside = true;
            W->wants_frame    = true;
        }
        const double* v = e->valuators.values;
        for (int i = 0; i < e->valuators.mask_len * 8; ++i)
        {
            if (!XIMaskIsSet(e->valuators.mask, i))
                continue;
            const double value = *v++;
            for (ScrollAxis& a : scroll_axes_)
            {
                if (a.device != e->deviceid || a.number != i)
                    continue;
                if (a.have_last)
                {
                    const float notches = (float)((value - a.last) / a.increment);
                    if (a.vertical)
                        W->in.wheel_y -= notches;   // down is positive here, Windows' wheel is the other way
                    else
                        W->in.wheel_x += notches;
                    W->wants_frame = true;
                }
                a.last      = value;
                a.have_last = true;
            }
        }
        break;
    }
    case XI_TouchBegin:
        dil::input::press(e->detail + 1, (float)e->event_x, (float)e->event_y, t, dil::PointerDevice::Touch, dil::kLeftButton, 1.0f, W->session);
        W->wants_frame = true;
        break;
    case XI_TouchUpdate:
        dil::input::move(e->detail + 1, (float)e->event_x, (float)e->event_y, t, dil::PointerDevice::Touch, 1.0f, W->session);
        W->wants_frame = true;
        break;
    case XI_TouchEnd:
        dil::input::release(e->detail + 1, (float)e->event_x, (float)e->event_y, t, dil::PointerDevice::Touch, dil::kLeftButton, W->session);
        W->wants_frame = true;
        break;
    default:
        break;
    }
}


//-----------------------------------------------------------------------------
// Windows of Window elements: toplevels transient for the main one
//-----------------------------------------------------------------------------

struct X11Display::X11Child final : public Child
{
    X11Display* d;
    ChildSpec   spec;
    Window      win;
    ::Window    xw = 0;
    egl::Surface* es = nullptr;
    bool        mapped = false;
    bool        tool_plain = false, maximised_req = false, fullscreen_req = false;   // see tool_type()
    bool        popup = false;    // a popup's: override-redirect, placed by create_popup() and place_popup()

    X11Child(X11Display* dd, const ChildSpec& sp) : d(dd), spec(sp) {}
    ~X11Child() override
    {
        d->children_.erase(std::remove(d->children_.begin(), d->children_.end(), this), d->children_.end());
        if (es) d->egl_.destroy_surface(es);
        if (xw) d->x_->XDestroyWindow(d->dpy_, xw);
        d->x_->XFlush(d->dpy_);
    }
    Window& window() override { return win; }
    bool make_current() override { return d->egl_.make_current(es); }
    bool swap() override { return d->egl_.swap(es); }
    bool can_draw() override { return win.configured && es; }
    void set_title(const std::string& t) override
    {
        d->x_->XStoreName(d->dpy_, xw, t.c_str());
        d->x_->XChangeProperty(d->dpy_, xw, d->atoms_.net_wm_name, d->atoms_.utf8, 8, PropModeReplace,
                               (const unsigned char*)t.c_str(), (int)t.size());
    }
    void resize(int lw, int lh) override
    {
        d->x_->XResizeWindow(d->dpy_, xw, (unsigned)std::max(1, (int)(lw * d->scale_ + 0.5f)), (unsigned)std::max(1, (int)(lh * d->scale_ + 0.5f)));
        d->x_->XFlush(d->dpy_);
    }
    void move(int lx, int ly) override
    {
        d->x_->XMoveResizeWindow(d->dpy_, xw, (int)(lx * d->scale_), (int)(ly * d->scale_), (unsigned)win.fb_w, (unsigned)win.fb_h);
        d->x_->XFlush(d->dpy_);
    }
    void show() override
    {
        if (!mapped)
        {
            mapped = true;
            if (popup)
                d->x_->XMapRaised(d->dpy_, xw);
            else
                d->x_->XMapWindow(d->dpy_, xw);
            d->x_->XFlush(d->dpy_);
        }
    }
    // A utility window is not allowed to maximise or go full screen by the window manager (mutter drops those from
    // _NET_WM_ALLOWED_ACTIONS): a tool window that is asked to is a normal one for as long as it is.
    void tool_type(bool plain)
    {
        if (!spec.tool || spec.dialog || tool_plain == plain)
            return;
        tool_plain = plain;
        Atom type = plain ? d->atoms_.type_normal : d->x_->XInternAtom(d->dpy_, "_NET_WM_WINDOW_TYPE_UTILITY", False);
        d->x_->XChangeProperty(d->dpy_, xw, d->atoms_.net_wm_type, XA_ATOM, 32, PropModeReplace, (unsigned char*)&type, 1);
    }
    void set_fullscreen(bool on) override
    {
        if (on)
            tool_type(true);
        msg(d->atoms_.fullscreen, 0, on);
        if (!on && !maximised_req)
            tool_type(false);
        fullscreen_req = on;
    }
    void set_maximised(bool on) override
    {
        if (on)
            tool_type(true);
        msg(d->atoms_.max_h, d->atoms_.max_v, on);
        if (!on && !fullscreen_req)
            tool_type(false);
        maximised_req = on;
    }
    void minimise() override { d->x_->XIconifyWindow(d->dpy_, xw, d->x_->XDefaultScreen(d->dpy_)); d->x_->XFlush(d->dpy_); }
    void raise() override { d->x_->XRaiseWindow(d->dpy_, xw); d->x_->XFlush(d->dpy_); }
    // Where the app asked for it (a remembered window, an x and y): the position is the user's, as far as the window
    // manager is concerned, or it places the window as it likes.
    void place_hints(XSizeHints& sh) const
    {
        if (!spec.placed)
            return;
        sh.flags |= USPosition | USSize | PWinGravity;
        sh.win_gravity = StaticGravity;   // the position is the client area's: what was reported, not the frame's
        sh.x      = (int)(spec.x * d->scale_);
        sh.y      = (int)(spec.y * d->scale_);
        sh.width  = std::max(1, (int)(spec.width * d->scale_ + 0.5f));
        sh.height = std::max(1, (int)(spec.height * d->scale_ + 0.5f));
    }
    // As X11Display::set_size_limits() for the main window. (Not yet compiled
    // or run on Linux.)
    void set_size_limits(int min_w, int min_h, int max_w, int max_h) override
    {
        if (!xw)
            return;
        XSizeHints* sh = d->x_->XAllocSizeHints();
        if (!sh)
            return;
        sh->flags      = PMinSize;
        sh->min_width  = std::max(1, (int)(min_w * d->scale_ + 0.5f));
        sh->min_height = std::max(1, (int)(min_h * d->scale_ + 0.5f));
        if (max_w > 0 || max_h > 0)
        {
            sh->flags     |= PMaxSize;
            sh->max_width  = max_w > 0 ? std::max(sh->min_width, (int)(max_w * d->scale_ + 0.5f)) : 32767;
            sh->max_height = max_h > 0 ? std::max(sh->min_height, (int)(max_h * d->scale_ + 0.5f)) : 32767;
        }
        place_hints(*sh);
        d->x_->XSetWMNormalHints(d->dpy_, xw, sh);
        int w = win.fb_w, h = win.fb_h;
        if (w > 0 && h > 0)
        {
            w = std::max(w, sh->min_width);
            h = std::max(h, sh->min_height);
            if (sh->flags & PMaxSize)
            {
                w = std::min(w, sh->max_width);
                h = std::min(h, sh->max_height);
            }
            if (w != win.fb_w || h != win.fb_h)
                d->x_->XResizeWindow(d->dpy_, xw, (unsigned)w, (unsigned)h);   // ConfigureNotify follows
        }
        d->x_->XFree(sh);
        d->x_->XFlush(d->dpy_);
    }
    struct Queued { Atom a, b; bool add; };
    std::vector<Queued> queued_;
    void frame_managed()
    {
        std::vector<Queued> q;
        q.swap(queued_);
        for (const Queued& r : q)
            msg(r.a, r.b, r.add);
    }
    void msg(Atom a, Atom b, bool add)
    {
        // The window manager has not taken it over yet (show() just asked): it ignores a _NET_WM_STATE message for a
        // window it does not manage, and reads the property when it does. So keep the property itself.
        bool managed = false;
        {
            Atom           type;
            int            fmt;
            unsigned long  n = 0, left;
            unsigned char* data = nullptr;
            if (d->x_->XGetWindowProperty(d->dpy_, xw, d->x_->XInternAtom(d->dpy_, "_NET_FRAME_EXTENTS", False), 0, 4, False,
                                          XA_CARDINAL, &type, &fmt, &n, &left, &data) == Success)
                managed = n == 4;
            if (data)
                d->x_->XFree(data);
        }
        if (!managed)
        {
            std::vector<Atom> st;
            Atom           type;
            int            fmt;
            unsigned long  n = 0, left;
            unsigned char* data = nullptr;
            if (d->x_->XGetWindowProperty(d->dpy_, xw, d->atoms_.net_wm_state, 0, 32, False, XA_ATOM, &type, &fmt, &n, &left,
                                          &data) == Success && data)
                st.assign((Atom*)data, (Atom*)data + n);
            if (data)
                d->x_->XFree(data);
            for (Atom x : { a, b })
            {
                if (!x)
                    continue;
                st.erase(std::remove(st.begin(), st.end(), x), st.end());
                if (add)
                    st.push_back(x);
            }
            d->x_->XChangeProperty(d->dpy_, xw, d->atoms_.net_wm_state, XA_ATOM, 32, PropModeReplace,
                                   (unsigned char*)st.data(), (int)st.size());
            d->x_->XFlush(d->dpy_);
            // ... and says it again once it has (frame_managed()), for one that read the property too early.
            queued_.push_back({ a, b, add });
            return;
        }
        XEvent e{};
        e.xclient.type = ClientMessage;
        e.xclient.window = xw;
        e.xclient.message_type = d->atoms_.net_wm_state;
        e.xclient.format = 32;
        e.xclient.data.l[0] = add ? 1 : 0;
        e.xclient.data.l[1] = (long)a;
        e.xclient.data.l[2] = (long)b;
        e.xclient.data.l[3] = 1;
        d->x_->XSendEvent(d->dpy_, d->root_, False, SubstructureNotifyMask | SubstructureRedirectMask, &e);
        d->x_->XFlush(d->dpy_);
    }
    bool create()
    {
        XVisualInfo tmpl{};
        tmpl.visualid = (VisualID)d->egl_.native_visual();
        int n = 0;
        XVisualInfo* vi = d->x_->XGetVisualInfo(d->dpy_, VisualIDMask, &tmpl, &n);
        if (!vi || n < 1)
            return false;
        const int w_px = std::max(1, (int)(spec.width * d->scale_ + 0.5f)), h_px = std::max(1, (int)(spec.height * d->scale_ + 0.5f));
        XSetWindowAttributes a{};
        a.colormap = d->cmap_;
        a.border_pixel = 0;
        a.event_mask = ExposureMask | StructureNotifyMask | KeyPressMask | KeyReleaseMask | ButtonPressMask | ButtonReleaseMask |
                       PointerMotionMask | EnterWindowMask | LeaveWindowMask | FocusChangeMask | PropertyChangeMask;
        const int x = spec.placed ? (int)(spec.x * d->scale_) : 0, y = spec.placed ? (int)(spec.y * d->scale_) : 0;
        xw = d->x_->XCreateWindow(d->dpy_, d->root_, x, y, (unsigned)w_px, (unsigned)h_px, 0, vi->depth, InputOutput, vi->visual,
                                  CWColormap | CWBorderPixel | CWEventMask, &a);
        d->x_->XFree(vi);
        if (!xw)
            return false;
        set_title(spec.title);
        Atom protos[] = { d->atoms_.wm_delete, d->atoms_.net_wm_ping };
        d->x_->XSetWMProtocols(d->dpy_, xw, protos, 2);
        if (spec.placed)
            if (XSizeHints* sh = d->x_->XAllocSizeHints())
            {
                place_hints(*sh);
                d->x_->XSetWMNormalHints(d->dpy_, xw, sh);
                d->x_->XFree(sh);
            }
        // Transient for the window of the Window it belongs to, or the main one; an independent one for none.
        if (!spec.independent)
            d->x_->XSetTransientForHint(d->dpy_, xw, d->owner_xw(spec.owner));
        Atom type = spec.dialog ? d->x_->XInternAtom(d->dpy_, "_NET_WM_WINDOW_TYPE_DIALOG", False)
                  : spec.tool   ? d->x_->XInternAtom(d->dpy_, "_NET_WM_WINDOW_TYPE_UTILITY", False)
                                : d->atoms_.type_normal;
        d->x_->XChangeProperty(d->dpy_, xw, d->atoms_.net_wm_type, XA_ATOM, 32, PropModeReplace, (unsigned char*)&type, 1);
        if (spec.frameless)
        {
            // _MOTIF_WM_HINTS: no decorations.
            long hints[5] = { 2, 0, 0, 0, 0 };
            Atom mh = d->x_->XInternAtom(d->dpy_, "_MOTIF_WM_HINTS", False);
            d->x_->XChangeProperty(d->dpy_, xw, mh, mh, 32, PropModeReplace, (unsigned char*)hints, 5);
        }
        if (spec.stay_on_top)
        {
            Atom st = d->x_->XInternAtom(d->dpy_, "_NET_WM_STATE_ABOVE", False);
            d->x_->XChangeProperty(d->dpy_, xw, d->atoms_.net_wm_state, XA_ATOM, 32, PropModeReplace, (unsigned char*)&st, 1);
        }
        if (XClassHint* ch = d->x_->XAllocClassHint())
        {
            std::string cls = d->spec_.app_id;
            ch->res_name = const_cast<char*>(cls.c_str());
            ch->res_class = const_cast<char*>(cls.c_str());
            d->x_->XSetClassHint(d->dpy_, xw, ch);
            d->x_->XFree(ch);
        }
        // XDND 5: drops onto a Window element's window too.
        {
            const Atom version = 5;
            d->x_->XChangeProperty(d->dpy_, xw, d->atoms_.xdnd_aware, XA_ATOM, 32, PropModeReplace,
                                   (unsigned char*)&version, 1);
        }
        d->select_xi2(xw);
        es = d->egl_.create_window(&xw);
        if (!es)
            return false;
        win.scale = d->scale_;
        win.fb_w = w_px;
        win.fb_h = h_px;
        win.logical_w = spec.width;
        win.logical_h = spec.height;
        win.configured = true;
        win.wants_frame = true;
        return true;
    }

    // A popup's window, at rx, ry on the root, w_px by h_px. Mapped once its first frame is drawn (show()).
    bool create_popup_window(int rx, int ry, int w_px, int h_px, bool tooltip)
    {
        popup = true;
        XVisualInfo tmpl{};
        tmpl.visualid = (VisualID)d->egl_.native_visual();
        int n = 0;
        XVisualInfo* vi = d->x_->XGetVisualInfo(d->dpy_, VisualIDMask, &tmpl, &n);
        if (!vi || n < 1)
            return false;
        w_px = std::max(1, w_px);
        h_px = std::max(1, h_px);
        XSetWindowAttributes a{};
        a.colormap          = d->cmap_;
        a.border_pixel      = 0;
        a.override_redirect = True;
        a.event_mask = ExposureMask | StructureNotifyMask | ButtonPressMask | ButtonReleaseMask | PointerMotionMask |
                       EnterWindowMask | LeaveWindowMask;
        xw = d->x_->XCreateWindow(d->dpy_, d->root_, rx, ry, (unsigned)w_px, (unsigned)h_px, 0, vi->depth, InputOutput,
                                  vi->visual, CWColormap | CWBorderPixel | CWEventMask | CWOverrideRedirect, &a);
        d->x_->XFree(vi);
        if (!xw)
            return false;
        // What it is, for a compositor that shadows or animates by type.
        Atom type = d->x_->XInternAtom(d->dpy_, tooltip ? "_NET_WM_WINDOW_TYPE_TOOLTIP" : "_NET_WM_WINDOW_TYPE_POPUP_MENU",
                                       False);
        d->x_->XChangeProperty(d->dpy_, xw, d->atoms_.net_wm_type, XA_ATOM, 32, PropModeReplace, (unsigned char*)&type, 1);
        d->select_xi2(xw);
        es = d->egl_.create_window(&xw);
        if (!es)
            return false;
        win.scale       = d->scale_;
        win.fb_w        = w_px;
        win.fb_h        = h_px;
        win.logical_w   = (int)(w_px / d->scale_ + 0.5f);
        win.logical_h   = (int)(h_px / d->scale_ + 0.5f);
        win.configured  = true;
        win.active      = false;
        win.wants_frame = true;
        return true;
    }
};

::Window X11Display::owner_xw(Child* owner) const
{
    return owner ? static_cast<X11Child*>(owner)->xw : xwin_;
}

bool X11Display::popups()
{
    // DIL_INLINE_POPUPS=1: drawn over the window they were opened from, as before 2026-10-27.
    const char* v = getenv("DIL_INLINE_POPUPS");
    return !(v && *v && *v != '0');
}

std::unique_ptr<Child> X11Display::create_popup(const host::PopupSpec& spec)
{
    int ox = 0, oy = 0;
    ::Window child = 0;
    x_->XTranslateCoordinates(dpy_, owner_xw(spec.owner), root_, 0, 0, &ox, &oy, &child);
    const int x = ox + (int)spec.frame.x, y = oy + (int)spec.frame.y;
    std::unique_ptr<X11Child> c(new X11Child(this, ChildSpec{}));
    children_.push_back(c.get());
    if (!c->create_popup_window(x, y, (int)(spec.frame.w + 0.5f), (int)(spec.frame.h + 0.5f), spec.passive))
        return nullptr;   // ~X11Child takes it off the list
    if (getenv("DIL_LOG_WINDOWS"))
        LOGI("popup window %dx%d px at %d,%d (root)", c->win.fb_w, c->win.fb_h, x, y);
    return c;
}

void X11Display::place_popup(Child& ch, const host::PopupSpec& spec)
{
    X11Child& c = static_cast<X11Child&>(ch);
    int ox = 0, oy = 0;
    ::Window child = 0;
    x_->XTranslateCoordinates(dpy_, owner_xw(spec.owner), root_, 0, 0, &ox, &oy, &child);
    const int x = ox + (int)spec.frame.x, y = oy + (int)spec.frame.y;
    const int w = std::max(1, (int)(spec.frame.w + 0.5f)), h = std::max(1, (int)(spec.frame.h + 0.5f));
    x_->XMoveResizeWindow(dpy_, c.xw, x, y, (unsigned)w, (unsigned)h);
    x_->XFlush(dpy_);
    if (w != c.win.fb_w || h != c.win.fb_h)
    {
        c.win.fb_w        = w;
        c.win.fb_h        = h;
        c.win.resized     = true;
        c.win.wants_frame = true;
    }
}

// The monitor the owner is on (XRandR's), in the owner's pixels; the whole root window without XRandR.
bool X11Display::work_area(Child* owner, const dil::Rect* at, dil::Rect& out)
{
    const ::Window ow = owner_xw(owner);
    int ox = 0, oy = 0;
    ::Window child = 0;
    x_->XTranslateCoordinates(dpy_, ow, root_, 0, 0, &ox, &oy, &child);
    if (!screen_px_.empty())
    {
        int i = -1;
        if (at)
        {
            // The screen `at` covers most of.
            const long nx0 = ox + (long)std::floor(at->x), ny0 = oy + (long)std::floor(at->y);
            const long nx1 = ox + (long)std::ceil(at->x + std::max(at->w, 1.0f));
            const long ny1 = oy + (long)std::ceil(at->y + std::max(at->h, 1.0f));
            long best = 0;
            for (size_t k = 0; k < screen_px_.size(); ++k)
            {
                const Rect4& r = screen_px_[k];
                const long w = std::min<long>(nx1, r.x + r.w) - std::max<long>(nx0, r.x);
                const long h = std::min<long>(ny1, r.y + r.h) - std::max<long>(ny0, r.y);
                if (w > 0 && h > 0 && w * h > best)
                {
                    best = w * h;
                    i    = (int)k;
                }
            }
        }
        if (i < 0)
            i = std::max(0, std::min(screen_index_of(ow), (int)screen_px_.size() - 1));
        const Rect4& r = screen_px_[(size_t)i];
        out = dil::Rect{ (float)(r.x - ox), (float)(r.y - oy), (float)r.w, (float)r.h };
        return true;
    }
    ::Window     root = 0;
    int          x = 0, y = 0;
    unsigned int rw = 0, rh = 0, bw = 0, depth = 0;
    if (!x_->XGetGeometry(dpy_, root_, &root, &x, &y, &rw, &rh, &bw, &depth))
        return false;
    out = dil::Rect{ (float)-ox, (float)-oy, (float)rw, (float)rh };
    return true;
}

std::unique_ptr<Child> X11Display::create_child(const ChildSpec& spec)
{
    std::unique_ptr<X11Child> c(new X11Child(this, spec));
    children_.push_back(c.get());
    if (!c->create())
        return nullptr;
    return c;
}

Window* X11Display::window_of(::Window w)
{
    X11Child* c = child_for(w);
    return c ? &c->win : &win_;
}

void X11Display::note_position(::Window w)
{
    X11Child* c = child_for(w);
    if (!c || c->popup)
        return;
    int       rx = 0, ry = 0;
    ::Window  ignore;
    if (x_->XTranslateCoordinates(dpy_, c->xw, root_, 0, 0, &rx, &ry, &ignore) && (c->win.x != rx || c->win.y != ry || !c->win.has_pos))
    {
        c->win.x = rx;
        c->win.y = ry;
        c->win.has_pos = true;
        c->win.resized = true;   // reported with the size
        c->win.wants_frame = true;
    }
}

void X11Display::child_managed(::Window w)
{
    if (X11Child* c = child_for(w))
        c->frame_managed();
}

bool X11Display::is_popup_window(::Window w)
{
    X11Child* c = child_for(w);
    return c && c->popup;
}

X11Display::X11Child* X11Display::child_for(::Window w)
{
    for (X11Child* c : children_)
        if (c->xw == w)
            return c;
    return nullptr;
}

//-----------------------------------------------------------------------------
// The screens there are
//-----------------------------------------------------------------------------
//
// Each connected XRandR output with a CRTC, the primary first, in
// device-independent pixels (X pixels over the scale); the output's name
// (DP-1, HDMI-1); manufacturer, model and serial number from its EDID; its
// work area where _NET_WORKAREA says one.

namespace {
X11Display* g_screens_x11 = nullptr;
int x11_screen_of(const dil::WindowState* w);
void x11_move_to_screen(const dil::WindowState* w, int i);
} // namespace

void X11Display::read_screens()
{
    const Xrandr& rr = Xrandr::get();
    std::vector<dil::screen::Info> list;
    std::vector<Rect4>             px;
    if (rr.ok)
    {
        if (rr_event_ < 0)
        {
            int ev = 0, err = 0;
            if (rr.QueryExtension(dpy_, &ev, &err))
            {
                rr_event_ = ev;   // + RRScreenChangeNotify (0)
                rr.SelectInput(dpy_, root_, 1 /* RRScreenChangeNotifyMask */);
            }
        }
        // The desktop's work area, which a panel leaves.
        long wa[4] = { 0, 0, 0, 0 };
        {
            Atom           type = 0;
            int            fmt  = 0;
            unsigned long  n = 0, left = 0;
            unsigned char* data = nullptr;
            if (x_->XGetWindowProperty(dpy_, root_, x_->XInternAtom(dpy_, "_NET_WORKAREA", False), 0, 4, False,
                                       XA_CARDINAL, &type, &fmt, &n, &left, &data) == Success && data)
            {
                if (n >= 4)
                    for (int i = 0; i < 4; ++i)
                        wa[i] = ((long*)data)[i];
                x_->XFree(data);
            }
        }
        const Atom edid_atom = x_->XInternAtom(dpy_, "EDID", False);
        if (DilXRRScreenResources* res = rr.GetScreenResourcesCurrent(dpy_, root_))
        {
            const DilRROutput primary = rr.GetOutputPrimary(dpy_, root_);
            for (int pass = 0; pass < 2; ++pass)   // the primary first
                for (int o = 0; o < res->noutput; ++o)
                {
                    if ((res->outputs[o] == primary) != (pass == 0))
                        continue;
                    DilXRROutputInfo* info = rr.GetOutputInfo(dpy_, res, res->outputs[o]);
                    if (!info)
                        continue;
                    DilXRRCrtcInfo* crtc = info->connection == 0 /* RR_Connected */ && info->crtc
                                               ? rr.GetCrtcInfo(dpy_, res, info->crtc) : nullptr;
                    if (crtc && crtc->width && crtc->height)
                    {
                        // The screens' refresh, from each one's mode's timings: what
                        // refresh_period() answers. One answer for the window whichever screen it
                        // is on, so only where they all agree -- and not for an interlaced or
                        // doubled mode, whose rate the timings alone do not give.
                        {
                            double hz = 0.0;
                            for (int m = 0; m < res->nmode; ++m)
                            {
                                const DilXRRModeInfo& mi = res->modes[m];
                                if (mi.id == crtc->mode && mi.hTotal && mi.vTotal &&
                                    !(mi.modeFlags & (0x10 /* RR_Interlace */ | 0x20 /* RR_DoubleScan */)))
                                    hz = (double)mi.dotClock / ((double)mi.hTotal * (double)mi.vTotal);
                            }
                            if (list.empty())
                                refresh_hz_ = hz;
                            else if (refresh_hz_ > 0.0 && !(hz > 0.0 && fabs(hz - refresh_hz_) < 0.01 * refresh_hz_))
                                refresh_hz_ = 0.0;
                        }
                        dil::screen::Info s;
                        s.name   = std::string(info->name, (size_t)info->nameLen);
                        s.x      = (float)crtc->x / scale_;
                        s.y      = (float)crtc->y / scale_;
                        s.width  = (float)crtc->width / scale_;
                        s.height = (float)crtc->height / scale_;
                        // Its work area: the screen, inside the desktop's.
                        int ax = crtc->x, ay = crtc->y, ar = crtc->x + (int)crtc->width,
                            ab = crtc->y + (int)crtc->height;
                        if (wa[2] > 0 && wa[3] > 0)
                        {
                            ax = std::max(ax, (int)wa[0]);
                            ay = std::max(ay, (int)wa[1]);
                            ar = std::min(ar, (int)(wa[0] + wa[2]));
                            ab = std::min(ab, (int)(wa[1] + wa[3]));
                            if (ar <= ax || ab <= ay)
                            {
                                ax = crtc->x; ay = crtc->y;
                                ar = crtc->x + (int)crtc->width; ab = crtc->y + (int)crtc->height;
                            }
                        }
                        s.avail_x      = (float)ax / scale_;
                        s.avail_y      = (float)ay / scale_;
                        s.avail_width  = (float)(ar - ax) / scale_;
                        s.avail_height = (float)(ab - ay) / scale_;
                        s.device_pixel_ratio = scale_;
                        if (info->mm_width)
                            s.pixel_density = (float)crtc->width / (float)info->mm_width;
                        Atom           type = 0;
                        int            fmt  = 0;
                        unsigned long  n = 0, left = 0;
                        unsigned char* data = nullptr;
                        if (rr.GetOutputProperty(dpy_, res->outputs[o], edid_atom, 0, 64, False, False,
                                                 AnyPropertyType, &type, &fmt, &n, &left, &data) == Success && data)
                        {
                            if (fmt == 8)
                                parse_edid(data, (size_t)n, s);
                            x_->XFree(data);
                        }
                        list.push_back(s);
                        px.push_back({ crtc->x, crtc->y, (int)crtc->width, (int)crtc->height });
                    }
                    if (crtc)
                        rr.FreeCrtcInfo(crtc);
                    rr.FreeOutputInfo(info);
                }
            rr.FreeScreenResources(res);
        }
    }
    screen_px_ = px;
    dil::screen::set_screens(list);
    if (!g_screens_x11)
    {
        g_screens_x11 = this;
        dil::screen::set_window_screen_hooks(&x11_screen_of, &x11_move_to_screen);
    }
}

// The screen holding the window's centre.
int X11Display::screen_index_of(::Window w)
{
    if (!w || screen_px_.empty())
        return 0;
    ::Window     root = 0, child = 0;
    int          x = 0, y = 0;
    unsigned int ww = 0, wh = 0, bw = 0, depth = 0;
    if (!x_->XGetGeometry(dpy_, w, &root, &x, &y, &ww, &wh, &bw, &depth))
        return 0;
    int cx = 0, cy = 0;
    x_->XTranslateCoordinates(dpy_, w, root_, (int)ww / 2, (int)wh / 2, &cx, &cy, &child);
    for (size_t i = 0; i < screen_px_.size(); ++i)
    {
        const Rect4& r = screen_px_[i];
        if (cx >= r.x && cx < r.x + r.w && cy >= r.y && cy < r.y + r.h)
            return (int)i;
    }
    return 0;
}

::Window X11Display::window_for(const dil::WindowState* w)
{
    if (!w)
        return xwin_;
    for (host::NativeWin* nw : host::native_windows())
        if (nw->kind == host::NativeWin::Kind::Window && nw->w == w && nw->child)
            return static_cast<X11Child*>(nw->child.get())->xw;
    return 0;
}

// Into the other screen, as far from its corner as it was from this one's,
// and kept inside it.
void X11Display::move_to_screen(::Window w, int i)
{
    if (!w || i < 0 || i >= (int)screen_px_.size())
        return;
    const Rect4& from = screen_px_[(size_t)screen_index_of(w)];
    const Rect4& to   = screen_px_[(size_t)i];
    ::Window     root = 0, child = 0;
    int          x = 0, y = 0;
    unsigned int ww = 0, wh = 0, bw = 0, depth = 0;
    if (!x_->XGetGeometry(dpy_, w, &root, &x, &y, &ww, &wh, &bw, &depth))
        return;
    int rx = 0, ry = 0;
    x_->XTranslateCoordinates(dpy_, w, root_, 0, 0, &rx, &ry, &child);
    int nx = to.x + (rx - from.x), ny = to.y + (ry - from.y);
    nx = std::max(to.x, std::min(nx, to.x + to.w - (int)ww));
    ny = std::max(to.y, std::min(ny, to.y + to.h - (int)wh));
    x_->XMoveResizeWindow(dpy_, w, nx, ny, ww, wh);
    x_->XFlush(dpy_);
}

void X11Display::screens_check(bool changed)
{
    if (changed)
        read_screens();
    bool moved = changed;
    std::vector<std::pair<::Window, int>> now;
    std::vector<::Window> ws(1, xwin_);
    for (X11Child* c : children_)
        if (c->xw && !c->popup)
            ws.push_back(c->xw);
    // One screen, or none known: every window is on screen 0, and a window
    // seen before needs no asking -- screen_index_of() is two round trips to
    // the server, and this runs for every ConfigureNotify of a drag (review
    // 2026-11-04d's open item, fixed 2026-11-04e).
    if (!changed && screen_px_.size() <= 1 && ws.size() == seen_on_.size())
    {
        bool all_seen = true;
        for (::Window w : ws)
            all_seen = all_seen && std::any_of(seen_on_.begin(), seen_on_.end(),
                                               [w](const std::pair<::Window, int>& s) { return s.first == w; });
        if (all_seen)
            return;
    }
    for (::Window w : ws)
    {
        const int i = screen_index_of(w);
        bool known = false;
        for (const auto& was : seen_on_)
            if (was.first == w)
            {
                known = true;
                moved = moved || was.second != i;
            }
        moved = moved || !known;
        now.push_back({ w, i });
    }
    seen_on_.swap(now);
    if (moved)
        dil::screen::window_screen_changed();
}

namespace {
int x11_screen_of(const dil::WindowState* w)
{
    return g_screens_x11 ? g_screens_x11->screen_index_of(g_screens_x11->window_for(w)) : 0;
}
void x11_move_to_screen(const dil::WindowState* w, int i)
{
    if (g_screens_x11)
        g_screens_x11->move_to_screen(g_screens_x11->window_for(w), i);
}
} // namespace

const dil::WindowState* X11Display::state_of(::Window w)
{
    if (X11Child* c = child_for(w))
        if (host::NativeWin* nw = host::native_window_of(c))
            if (nw->kind == host::NativeWin::Kind::Window)
                return nw->w;
    return nullptr;
}

//-----------------------------------------------------------------------------
// The XDND source: an Automatic drag of ours going out
//-----------------------------------------------------------------------------
//
// Started from a frame with a mouse button down: the pointer, and the keyboard
// for Escape, are grabbed on the main window, so every move and the release
// come here wherever the pointer is. The XdndAware window under it hears
// XdndEnter (version 5 or what it says, our types -- XdndTypeList when more
// than three), XdndPosition (one at a time, each answered by an XdndStatus),
// XdndLeave and, let go over one that took it, XdndDrop; it asks for the data
// through XdndSelection, which we own until another drag takes it. Over one of
// our own windows nothing is sent: the drag goes to dil::external_drag_* as the
// app's own. The drop is reported as soon as it is sent -- whether the other
// app's XdndFinished comes is not waited for.

bool X11Display::drag_out_start(const dil::DragOut& out)
{
    ::Window     r = 0, c = 0;
    int          rx = 0, ry = 0, wx = 0, wy = 0;
    unsigned int mask = 0;
    if (out_.on || !x_->XQueryPointer(dpy_, root_, &r, &c, &rx, &ry, &wx, &wy, &mask) ||
        !(mask & (Button1Mask | Button2Mask | Button3Mask)))
        return false;   // let go already, or a touch: it stays in the app
    std::vector<std::pair<Atom, std::string>> items;
    auto add = [&](const char* name, const std::string& b) { items.push_back({ x_->XInternAtom(dpy_, name, False), b }); };
    for (const auto& kv : out.data)
    {
        if (kv.first == "text/plain")
        {
            add("UTF8_STRING", kv.second);
            add("text/plain;charset=utf-8", kv.second);
            add("text/plain", kv.second);
        }
        else
            add(kv.first.c_str(), kv.second);
    }
    if (!out.urls.empty())
    {
        std::string list;
        for (const std::string& u : out.urls)
            list += u + "\r\n";   // RFC 2483's line ends
        add("text/uri-list", list);
    }
    if (items.empty())
        return false;
    // The grab is taken on a window that is on screen: the main one is not when the program shows
    // only Window elements (a file manager's windows), and a grab on it was refused as not viewable
    // -- no drag out ever began. The Window element the pointer is in, then.
    ::Window grab = xwin_;
    for (X11Child* ch : children_)
        if (ch->mapped && !ch->popup && (ch->win.pointer_inside || ch->win.held))
            grab = ch->xw;
    if (x_->XGrabPointer(dpy_, grab, False, ButtonPressMask | ButtonReleaseMask | PointerMotionMask, GrabModeAsync,
                         GrabModeAsync, None, None, CurrentTime) != GrabSuccess)
        return false;
    x_->XGrabKeyboard(dpy_, grab, False, GrabModeAsync, GrabModeAsync, CurrentTime);
    dnd_items_ = items;
    out_       = Out();
    out_.on    = true;
    out_.ended = out.ended;
    for (const auto& it : items)
        out_.types.push_back(it.first);
    x_->XChangeProperty(dpy_, xwin_, atoms_.xdnd_type_list, XA_ATOM, 32, PropModeReplace,
                        (unsigned char*)out_.types.data(), (int)out_.types.size());
    x_->XSetSelectionOwner(dpy_, atoms_.xdnd_selection, xwin_, CurrentTime);
    // The grab has the pointer from here: what each of our windows held ends as a cancel.
    win_.in.cancel    = true;
    win_.wants_frame  = true;
    for (X11Child* ch : children_)
    {
        ch->win.in.cancel   = true;
        ch->win.wants_frame = true;
    }
    out_motion(rx, ry, CurrentTime);
    x_->XFlush(dpy_);
    return true;
}

bool X11Display::out_event(XEvent& ev)
{
    switch (ev.type)
    {
    case MotionNotify:
        out_motion(ev.xmotion.x_root, ev.xmotion.y_root, ev.xmotion.time);
        return true;
    case ButtonPress:
        return true;
    case ButtonRelease:
        if (ev.xbutton.button >= 4 && ev.xbutton.button <= 7)
            return true;   // a wheel notch
        out_release(ev.xbutton.x_root, ev.xbutton.y_root, ev.xbutton.time);
        return true;
    case KeyPress:
        if (x_->XLookupKeysym(&ev.xkey, 0) == 0xff1b)   // XK_Escape
        {
            out_leave();
            out_finish(false);
        }
        return true;
    case KeyRelease:
        return true;
    case ClientMessage:
        if (ev.xclient.message_type == atoms_.xdnd_status && (::Window)ev.xclient.data.l[0] == out_.target)
        {
            out_.waiting  = false;
            out_.accepted = (ev.xclient.data.l[1] & 1) != 0;
            if (out_.pending)
            {
                out_.pending = false;
                out_position();
            }
            return true;
        }
        return false;
    default:
        return false;
    }
}

// The XdndAware window under (rx, ry) on the root -- a toplevel's client, below
// its window manager's frame -- and the version it speaks, or 0.
::Window X11Display::xdnd_target(int rx, int ry, long& version)
{
    ::Window w = root_;
    for (int depth = 0; depth < 16; ++depth)
    {
        int      x = 0, y = 0;
        ::Window child = 0;
        if (!x_->XTranslateCoordinates(dpy_, root_, w, rx, ry, &x, &y, &child) || !child)
            return 0;
        w = child;
        Atom           type = 0;
        int            fmt  = 0;
        unsigned long  n = 0, left = 0;
        unsigned char* data = nullptr;
        if (x_->XGetWindowProperty(dpy_, w, atoms_.xdnd_aware, 0, 1, False, XA_ATOM, &type, &fmt, &n, &left, &data) ==
                Success && data)
        {
            const bool aware = type == XA_ATOM && n == 1;
            version = aware ? (long)((Atom*)data)[0] : 0;
            x_->XFree(data);
            if (aware && version >= 3)
                return w;
        }
    }
    return 0;
}

void X11Display::out_send(::Window to, Atom type, long l1, long l2, long l3, long l4)
{
    XEvent e{};
    e.xclient.type         = ClientMessage;
    e.xclient.display      = dpy_;
    e.xclient.window       = to;
    e.xclient.message_type = type;
    e.xclient.format       = 32;
    e.xclient.data.l[0]    = (long)xwin_;
    e.xclient.data.l[1]    = l1;
    e.xclient.data.l[2]    = l2;
    e.xclient.data.l[3]    = l3;
    e.xclient.data.l[4]    = l4;
    x_->XSendEvent(dpy_, to, False, NoEventMask, &e);
    x_->XFlush(dpy_);
}

void X11Display::out_motion(int rx, int ry, Time t)
{
    out_.rx   = rx;
    out_.ry   = ry;
    out_.time = t;
    long           version = 0;
    const ::Window target  = xdnd_target(rx, ry, version);
    if (target != out_.target)
    {
        out_leave();
        out_.target   = target;
        out_.version  = version < 5 ? version : 5;
        out_.ours     = target && (target == xwin_ || child_for(target));
        out_.entered  = false;
        out_.accepted = false;
        out_.waiting  = false;
        out_.pending  = false;
        if (target && !out_.ours)
        {
            const size_t n = out_.types.size();
            out_send(target, atoms_.xdnd_enter, (out_.version << 24) | (n > 3 ? 1 : 0), n > 0 ? (long)out_.types[0] : 0,
                     n > 1 ? (long)out_.types[1] : 0, n > 2 ? (long)out_.types[2] : 0);
        }
    }
    if (!target)
        return;
    if (out_.ours)
    {
        int      wx = 0, wy = 0;
        ::Window child = 0;
        x_->XTranslateCoordinates(dpy_, root_, target, rx, ry, &wx, &wy, &child);
        const dil::Vec2         at((float)wx, (float)wy);
        const dil::WindowState* st = state_of(target);
        dnd_keys();
        if (!out_.entered)
            dil::external_drag_enter(at, st);
        else
            dil::external_drag_move(at, st);
        out_.entered  = true;
        out_.accepted = dil::external_drag_over(at, st);
        window_of(target)->wants_frame = true;
    }
    else if (out_.waiting)
        out_.pending = true;
    else
        out_position();
}

void X11Display::out_position()
{
    out_send(out_.target, atoms_.xdnd_position, 0, ((long)out_.rx << 16) | (out_.ry & 0xFFFF), (long)out_.time,
             (long)atoms_.xdnd_copy);
    out_.waiting = true;
}

void X11Display::out_leave()
{
    if (!out_.target)
        return;
    if (out_.ours)
    {
        if (out_.entered)
            dil::external_drag_leave();
    }
    else
        out_send(out_.target, atoms_.xdnd_leave, 0, 0, 0, 0);
    out_.target  = 0;
    out_.entered = false;
}

void X11Display::out_release(int rx, int ry, Time t)
{
    out_motion(rx, ry, t);
    bool dropped = false;
    if (out_.target && out_.ours)
    {
        int      wx = 0, wy = 0;
        ::Window child = 0;
        x_->XTranslateCoordinates(dpy_, root_, out_.target, rx, ry, &wx, &wy, &child);
        // What it carries is said: the runtime knows it for a drag an element began, and takes none of
        // this then; one a program handed the host itself landed with nothing in it (as on Wayland).
        std::vector<std::string> files;
        std::string              text;
        for (const auto& it : dnd_items_)
            if (it.first == atoms_.uri_list)
                for (size_t at = 0; at < it.second.size();)
                {
                    size_t end = it.second.find('\n', at);
                    if (end == std::string::npos)
                        end = it.second.size();
                    std::string line = it.second.substr(at, end - at);
                    at = end + 1;
                    if (!line.empty() && line.back() == '\r')
                        line.pop_back();
                    if (line.empty() || line[0] == '#')
                        continue;
                    if (line.compare(0, 7, "file://") == 0)
                    {
                        std::string path;
                        path += dil::percent_decoded(line, 7);
                        const size_t slash = path.find('/');
                        files.push_back(slash == std::string::npos ? path : path.substr(slash));
                    }
                    else if (text.empty())
                        text = line;
                }
        if (files.empty() && text.empty())
            for (const auto& it : dnd_items_)
                if (it.first == atoms_.text_plain_utf8)
                    text = it.second;
        dnd_keys();
        dropped = dil::external_drag_drop(dil::Vec2((float)wx, (float)wy), files, text, state_of(out_.target));
        out_.target = 0;
    }
    else if (out_.target && out_.accepted)
    {
        out_send(out_.target, atoms_.xdnd_drop, 0, (long)t, 0, 0);
        dropped     = true;
        out_.target = 0;
    }
    else
        out_leave();
    out_finish(dropped);
}

void X11Display::out_finish(bool dropped)
{
    x_->XUngrabPointer(dpy_, CurrentTime);
    x_->XUngrabKeyboard(dpy_, CurrentTime);
    x_->XFlush(dpy_);
    out_.on = false;
    void (*ended)(bool) = out_.ended;
    out_.ended          = nullptr;
    win_.wants_frame    = true;
    if (ended)
        ended(dropped);
}

//-----------------------------------------------------------------------------
// Clipboard: the CLIPBOARD selection (ICCCM), as text
//-----------------------------------------------------------------------------

void X11Display::set_clipboard_text(const std::string& text)
{
    clip_text_  = text;
    clip_items_.clear();
    clip_owner_ = true;
    x_->XSetSelectionOwner(dpy_, atoms_.clipboard, xwin_, CurrentTime);
    x_->XFlush(dpy_);
}

void X11Display::selection_request(const XSelectionRequestEvent& r)
{
    XEvent reply{};
    reply.xselection.type      = SelectionNotify;
    reply.xselection.display   = r.display;
    reply.xselection.requestor = r.requestor;
    reply.xselection.selection = r.selection;
    reply.xselection.target    = r.target;
    reply.xselection.time      = r.time;
    reply.xselection.property  = None;   // refused, unless we answer below
    const Atom prop = r.property != None ? r.property : r.target;
    // What our drag carries, asked for by the window it was dropped on (H7).
    if (r.selection == atoms_.xdnd_selection && !dnd_items_.empty())
    {
        if (r.target == atoms_.targets)
        {
            std::vector<Atom> t(1, atoms_.targets);
            for (const auto& it : dnd_items_)
                t.push_back(it.first);
            x_->XChangeProperty(dpy_, r.requestor, prop, XA_ATOM, 32, PropModeReplace, (unsigned char*)t.data(),
                                (int)t.size());
            reply.xselection.property = prop;
        }
        else
            for (const auto& it : dnd_items_)
                if (it.first == r.target)
                {
                    put_answer(r.requestor, prop, it.first, it.second);
                    reply.xselection.property = prop;
                    break;
                }
    }
    else if (clip_owner_ && r.selection == atoms_.clipboard)
    {
        if (r.target == atoms_.targets)
        {
            std::vector<Atom> t;
            t.push_back(atoms_.targets);
            if (clip_items_.empty())
                t.insert(t.end(), { atoms_.utf8, XA_STRING, atoms_.text });
            for (const auto& it : clip_items_)
                t.push_back(it.first);
            x_->XChangeProperty(dpy_, r.requestor, prop, XA_ATOM, 32, PropModeReplace, (unsigned char*)t.data(),
                                (int)t.size());
            reply.xselection.property = prop;
        }
        else if (!clip_items_.empty())
        {
            for (const auto& it : clip_items_)
                if (it.first == r.target)
                {
                    put_answer(r.requestor, prop, it.first, it.second);
                    reply.xselection.property = prop;
                    break;
                }
        }
        else if (r.target == atoms_.utf8 || r.target == XA_STRING || r.target == atoms_.text)
        {
            put_answer(r.requestor, prop, r.target == XA_STRING ? XA_STRING : atoms_.utf8, clip_text_);
            reply.xselection.property = prop;
        }
    }
    x_->XSendEvent(dpy_, r.requestor, False, 0, &reply);
    x_->XFlush(dpy_);
}

// What one ChangeProperty may carry, less room for the request itself; at most
// 256 KiB a piece, so a requestor reading pieces is never kept long (review
// 2026-11-04d: a bigger answer went in one request, which the server refused
// with BadLength past its limit -- 256 KiB without BIG-REQUESTS -- and the
// paste got nothing).
size_t X11Display::piece_bytes()
{
    long units = x_->XExtendedMaxRequestSize(dpy_);
    if (units <= 0)
        units = x_->XMaxRequestSize(dpy_);
    const size_t bytes = units > 0 ? (size_t)units * 4 : 65536;
    const size_t room  = bytes > 4096 ? bytes - 4096 : bytes / 2;
    return std::min<size_t>(room, 256 * 1024);
}

void X11Display::put_answer(::Window requestor, Atom prop, Atom type, const std::string& data)
{
    const size_t piece = piece_bytes();
    if (data.size() <= piece)
    {
        x_->XChangeProperty(dpy_, requestor, prop, type, 8, PropModeReplace, (const unsigned char*)data.data(),
                            (int)data.size());
        return;
    }
    // A requestor that went away mid-transfer never deletes again: what it
    // left behind goes after a while, and the same property asked again
    // starts over.
    const double now = now_seconds();
    for (size_t i = 0; i < incr_out_.size();)
        if (now - incr_out_[i].started > 30.0 ||
            (incr_out_[i].requestor == requestor && incr_out_[i].prop == prop))
            incr_out_.erase(incr_out_.begin() + (long)i);
        else
            ++i;
    // The deletes are PropertyNotify events on the requestor's window, which
    // this client hears only with PropertyChangeMask selected there. Our own
    // windows have it already, and selecting would replace their mask.
    if (requestor != xwin_ && !child_for(requestor))
        x_->XSelectInput(dpy_, requestor, PropertyChangeMask);
    IncrOut o;
    o.requestor = requestor;
    o.prop      = prop;
    o.type      = type;
    o.data      = data;
    o.started   = now;
    incr_out_.push_back(std::move(o));
    const long size = (long)data.size();   // a lower bound, ICCCM says; here the exact size
    x_->XChangeProperty(dpy_, requestor, prop, atoms_.incr, 32, PropModeReplace, (const unsigned char*)&size, 1);
}

// The requestor deleted an INCR property: the next piece, or the empty one
// that ends it. False when the event is no transfer of ours.
bool X11Display::incr_deleted(const XPropertyEvent& p)
{
    if (p.state != PropertyDelete)
        return false;
    for (size_t i = 0; i < incr_out_.size(); ++i)
    {
        IncrOut& o = incr_out_[i];
        if (o.requestor != p.window || o.prop != p.atom)
            continue;
        const size_t n = std::min(piece_bytes(), o.data.size() - o.at);
        x_->XChangeProperty(dpy_, o.requestor, o.prop, o.type, 8, PropModeReplace,
                            (const unsigned char*)o.data.data() + o.at, (int)n);
        o.at += n;
        if (n == 0)
        {
            // The empty piece is out: done.
            const ::Window w = o.requestor;
            incr_out_.erase(incr_out_.begin() + (long)i);
            bool more = false;
            for (const IncrOut& other : incr_out_)
                more = more || other.requestor == w;
            if (!more && w != xwin_ && !child_for(w))
                x_->XSelectInput(dpy_, w, NoEventMask);
        }
        x_->XFlush(dpy_);
        return true;
    }
    return false;
}

std::string X11Display::clipboard_text()
{
    if (clip_owner_)
    {
        // clipboard_put()'s items carry their text themselves (HTML with its
        // plain text, copied files); clip_text_ is set_clipboard_text()'s only.
        // Pasted back into the app, it came out empty (review 2026-11-04b).
        for (Atom want : { atoms_.utf8, atoms_.text_plain_utf8, atoms_.text_plain, (Atom)XA_STRING, atoms_.text })
            for (const auto& it : clip_items_)
                if (it.first == want)
                    return it.second;
        return clip_text_;
    }
    std::string out;
    convert_clipboard(atoms_.utf8, out);
    return out;
}

std::vector<std::string> X11Display::clipboard_types()
{
    std::vector<std::string> out;
    if (clip_owner_)
    {
        if (clip_items_.empty())
            out.push_back("text/plain;charset=utf-8");
        for (const auto& it : clip_items_)
            if (char* n = x_->XGetAtomName(dpy_, it.first))
            {
                out.push_back(n);
                x_->XFree(n);
            }
        return out;
    }
    std::string raw;
    Atom        type = None;
    if (!convert_clipboard(atoms_.targets, raw, &type) || raw.size() % sizeof(Atom) != 0)
        return out;
    // Format-32 property data comes back as longs, one per atom.
    const Atom* a = (const Atom*)raw.data();
    for (size_t i = 0; i < raw.size() / sizeof(Atom); ++i)
        if (char* n = x_->XGetAtomName(dpy_, a[i]))
        {
            out.push_back(n);
            x_->XFree(n);
        }
    return out;
}

bool X11Display::clipboard_read(const std::string& mime, std::string& out)
{
    const Atom want = x_->XInternAtom(dpy_, mime.c_str(), False);
    if (clip_owner_)
    {
        for (const auto& it : clip_items_)
            if (it.first == want)
            {
                out = it.second;
                return true;
            }
        return false;
    }
    return convert_clipboard(want, out) && !out.empty();
}

void X11Display::clipboard_put(const std::vector<std::pair<std::string, std::string>>& items)
{
    clip_items_.clear();
    clip_text_.clear();
    for (const auto& it : items)
        clip_items_.push_back({ x_->XInternAtom(dpy_, it.first.c_str(), False), it.second });
    clip_owner_ = true;
    x_->XSetSelectionOwner(dpy_, atoms_.clipboard, xwin_, CurrentTime);
    x_->XFlush(dpy_);
}

// The clipboard converted to `target` by its owner, into `out` (format 8 as bytes, format 32 as the longs
// the property holds).
bool X11Display::convert_clipboard(Atom target, std::string& out, Atom* type_out)
{
    if (x_->XGetSelectionOwner(dpy_, atoms_.clipboard) == None)
        return false;
    clip_arrived_ = false;
    x_->XDeleteProperty(dpy_, xwin_, atoms_.dil_clip);
    x_->XConvertSelection(dpy_, atoms_.clipboard, target, atoms_.dil_clip, xwin_, CurrentTime);
    x_->XFlush(dpy_);
    // The owner answers with a SelectionNotify; the rest of the events go on being handled meanwhile.
    const double until = now_seconds() + 1.5;
    while (!clip_arrived_)
    {
        const double left = until - now_seconds();
        if (left <= 0.0)
            return false;
        if (x_->XPending(dpy_) == 0)
        {
            struct pollfd p = { fd_, POLLIN, 0 };
            if (poll(&p, 1, (int)(left * 1000.0) + 1) <= 0)
                return false;
        }
        XEvent ev;
        x_->XNextEvent(dpy_, &ev);
        handle(ev);
    }
    Atom           type;
    int            fmt;
    unsigned long  n, left;
    unsigned char* data = nullptr;
    bool           got  = false;
    bool           incr = false;
    if (x_->XGetWindowProperty(dpy_, xwin_, atoms_.dil_clip, 0, 1 << 24, True, AnyPropertyType, &type, &fmt, &n, &left,
                               &data) == Success &&
        data)
    {
        incr = type == atoms_.incr;
        if (!incr && (fmt == 8 || fmt == 32))
        {
            out.assign((const char*)data, (size_t)n * (fmt == 32 ? sizeof(long) : 1));
            got = true;
        }
        if (type_out)
            *type_out = type;
        x_->XFree(data);
    }
    if (!incr)
        return got;

    // INCR: a big selection (a screenshot's PNG) arrives in pieces. The delete
    // above said "ready"; each piece is a PropertyNotify(NewValue) on the same
    // property, read with delete on to ask for the next, until an empty one
    // ends it. The window's mask has PropertyChangeMask.
    out.clear();
    const double incr_until = now_seconds() + 10.0;
    for (;;)
    {
        bool piece = false;
        while (!piece)
        {
            const double left_s = incr_until - now_seconds();
            if (left_s <= 0.0)
                return false;
            if (x_->XPending(dpy_) == 0)
            {
                struct pollfd p = { fd_, POLLIN, 0 };
                if (poll(&p, 1, (int)(left_s * 1000.0) + 1) <= 0)
                    return false;
            }
            XEvent ev;
            x_->XNextEvent(dpy_, &ev);
            if (ev.type == PropertyNotify && ev.xproperty.window == xwin_ &&
                ev.xproperty.atom == atoms_.dil_clip && ev.xproperty.state == PropertyNewValue)
                piece = true;
            else
                handle(ev);
        }
        data = nullptr;
        if (x_->XGetWindowProperty(dpy_, xwin_, atoms_.dil_clip, 0, 1 << 24, True, AnyPropertyType, &type, &fmt, &n,
                                   &left, &data) != Success)
            return false;
        const bool end = n == 0;
        if (data)
        {
            if (!end && fmt == 8)
                out.append((const char*)data, (size_t)n);
            x_->XFree(data);
        }
        if (end)
        {
            if (type_out && type != None)
                *type_out = type;
            return !out.empty();
        }
    }
}

//-----------------------------------------------------------------------------
// XDND: drags from other apps
//-----------------------------------------------------------------------------
//
// The source sends Enter (its types), Position (root coordinates) as the
// pointer moves, then Leave or Drop; each Position is answered with Status,
// the Drop with a selection request and then Finished. File managers offer
// text/uri-list, editors text.

// The keys held, for the drag over a window of ours (another app's, or ours out on the display): the
// window has not the keyboard, but the server says what is down with the pointer's place. To the runtime as
// a drop target's word (dil::external_drag_actions()): a DropArea proposes by them, and the answer to the
// source is the action it took.
void X11Display::dnd_keys()
{
    ::Window     r = 0, c = 0;
    int          rx = 0, ry = 0, wx = 0, wy = 0;
    unsigned int mask = 0;
    int          mods = 0;
    if (x_->XQueryPointer(dpy_, root_, &r, &c, &rx, &ry, &wx, &wy, &mask))
        mods = ((mask & ShiftMask) ? (int)dil::keys::ShiftModifier : 0) |
               ((mask & ControlMask) ? (int)dil::keys::ControlModifier : 0) |
               ((mask & Mod1Mask) ? (int)dil::keys::AltModifier : 0);
    // Under Xwayland, with the drag come from a Wayland program, the X server has not the keyboard and its
    // word of the keys is an old one. What the compositor's bridge does pass on is the action the keys
    // forced, as the one the source asks for: a move asked for is Shift held (a copy says nothing -- it is
    // also what is asked for with no key, so Ctrl cannot be told from none there).
    if (!out_.on && dnd_asked_ == atoms_.xdnd_move && !(mods & dil::keys::ControlModifier))
        mods |= dil::keys::ShiftModifier;
    dil::external_drag_actions(dil::CopyAction | dil::MoveAction | dil::LinkAction, mods);
}

long X11Display::dnd_action_atom()
{
    const int a = dil::external_drag_action();
    return (long)(a == dil::MoveAction ? atoms_.xdnd_move : a == dil::LinkAction ? atoms_.xdnd_link : atoms_.xdnd_copy);
}

void X11Display::dnd_status(bool take)
{
    XEvent e{};
    e.xclient.type         = ClientMessage;
    e.xclient.display      = dpy_;
    e.xclient.window       = dnd_source_;
    e.xclient.message_type = atoms_.xdnd_status;
    e.xclient.format       = 32;
    e.xclient.data.l[0]    = (long)dnd_window_;
    e.xclient.data.l[1]    = (take ? 1 : 0) | 2;   // 2: send positions even inside the same rectangle
    e.xclient.data.l[4]    = take ? dnd_action_atom() : 0;
    x_->XSendEvent(dpy_, dnd_source_, False, NoEventMask, &e);
    x_->XFlush(dpy_);
}

void X11Display::dnd_message(const XClientMessageEvent& m)
{
    if (m.message_type == atoms_.xdnd_enter)
    {
        dnd_window_  = m.window;
        dnd_source_  = (::Window)m.data.l[0];
        dnd_version_ = (m.data.l[1] >> 24) & 0xFF;
        dnd_type_    = 0;
        dnd_asked_   = 0;
        dnd_entered_ = false;
        dnd_dropping_ = false;
        std::vector<Atom> types;
        if (m.data.l[1] & 1)
        {
            Atom           type;
            int            fmt;
            unsigned long  n, left;
            unsigned char* data = nullptr;
            if (x_->XGetWindowProperty(dpy_, dnd_source_, atoms_.xdnd_type_list, 0, 1024, False, XA_ATOM, &type, &fmt,
                                       &n, &left, &data) == Success && data)
            {
                for (unsigned long i = 0; i < n; ++i)
                    types.push_back(((Atom*)data)[i]);
                x_->XFree(data);
            }
        }
        else
            for (int i = 2; i < 5; ++i)
                if (m.data.l[i])
                    types.push_back((Atom)m.data.l[i]);
        for (Atom want : { atoms_.uri_list, atoms_.utf8, atoms_.text_plain_utf8, atoms_.text_plain })
            for (Atom t : types)
                if (!dnd_type_ && t == want)
                    dnd_type_ = want;
        return;
    }
    if ((::Window)m.data.l[0] != dnd_source_)
        return;
    if (m.message_type == atoms_.xdnd_position)
    {
        const int rx = (int)((m.data.l[2] >> 16) & 0xFFFF), ry = (int)(m.data.l[2] & 0xFFFF);
        int       wx = 0, wy = 0;
        ::Window  child = 0;
        x_->XTranslateCoordinates(dpy_, root_, dnd_window_, rx, ry, &wx, &wy, &child);
        dnd_at_ = dil::Vec2((float)wx, (float)wy);
        dnd_asked_ = dnd_version_ >= 2 ? (Atom)m.data.l[4] : 0;
        if (dnd_type_)
        {
            dnd_keys();
            if (!dnd_entered_)
                dil::external_drag_enter(dnd_at_, state_of(dnd_window_));
            else
                dil::external_drag_move(dnd_at_, state_of(dnd_window_));
            dnd_entered_ = true;
        }
        dnd_status(dnd_type_ && dil::external_drag_over(dnd_at_, state_of(dnd_window_)));
    }
    else if (m.message_type == atoms_.xdnd_leave)
    {
        // Let go over us and its data asked for: a source that says Leave before the data has come
        // (the compositor's bridge from Wayland does) has not taken the drop back -- heard as a leave, the
        // DropArea was told the drag had gone and the drop then landed on nothing.
        if (dnd_dropping_)
            return;
        if (dnd_entered_)
            dil::external_drag_leave();
        dnd_entered_ = false;
        dnd_source_  = 0;
    }
    else if (m.message_type == atoms_.xdnd_drop)
    {
        if (!dnd_type_ || !dil::external_drag_over(dnd_at_, state_of(dnd_window_)))
        {
            if (dnd_entered_)
                dil::external_drag_leave();
            dnd_entered_ = false;
            XEvent e{};
            e.xclient.type         = ClientMessage;
            e.xclient.display      = dpy_;
            e.xclient.window       = dnd_source_;
            e.xclient.message_type = atoms_.xdnd_finished;
            e.xclient.format       = 32;
            e.xclient.data.l[0]    = (long)dnd_window_;
            x_->XSendEvent(dpy_, dnd_source_, False, NoEventMask, &e);
            x_->XFlush(dpy_);
            dnd_source_ = 0;
            return;
        }
        // The data comes as a SelectionNotify (dnd_selection()). The keys are read now, as it is let go:
        // by the time the data has come they may be up.
        dnd_keys();
        dnd_dropping_ = true;
        const Time t = dnd_version_ >= 1 ? (Time)m.data.l[2] : CurrentTime;
        x_->XDeleteProperty(dpy_, xwin_, atoms_.dil_dnd);
        x_->XConvertSelection(dpy_, atoms_.xdnd_selection, dnd_type_, atoms_.dil_dnd, xwin_, t);
        x_->XFlush(dpy_);
    }
}

void X11Display::dnd_selection(const XSelectionEvent& s)
{
    std::string body;
    if (s.property != None)
    {
        Atom           type;
        int            fmt;
        unsigned long  n, left;
        unsigned char* data = nullptr;
        if (x_->XGetWindowProperty(dpy_, xwin_, atoms_.dil_dnd, 0, 1 << 24, True, AnyPropertyType, &type, &fmt, &n,
                                   &left, &data) == Success && data)
        {
            if (fmt == 8)
                body.assign((const char*)data, (size_t)n);
            x_->XFree(data);
        }
    }
    std::vector<std::string> files;
    std::string              text;
    if (dnd_type_ == atoms_.uri_list)
    {
        size_t at = 0;
        while (at < body.size())
        {
            size_t end = body.find('\n', at);
            if (end == std::string::npos)
                end = body.size();
            std::string line = body.substr(at, end - at);
            at = end + 1;
            if (!line.empty() && line.back() == '\r')
                line.pop_back();
            if (line.empty() || line[0] == '#')
                continue;
            if (line.compare(0, 7, "file://") == 0)
            {
                std::string path;
                path += dil::percent_decoded(line, 7);   // checked escapes (review 2026-11-08)
                const size_t slash = path.find('/');   // file://host/path: the host goes
                files.push_back(slash == std::string::npos ? path : path.substr(slash));
            }
            else if (text.empty())
                text = line;
        }
    }
    else
        text = body;
    const bool took = dil::external_drag_drop(dnd_at_, files, text, state_of(dnd_window_));
    dnd_entered_  = false;
    dnd_dropping_ = false;
    if (dnd_source_)
    {
        XEvent e{};
        e.xclient.type         = ClientMessage;
        e.xclient.display      = dpy_;
        e.xclient.window       = dnd_source_;
        e.xclient.message_type = atoms_.xdnd_finished;
        e.xclient.format       = 32;
        e.xclient.data.l[0]    = (long)dnd_window_;
        e.xclient.data.l[1]    = took ? 1 : 0;
        e.xclient.data.l[2]    = took ? dnd_action_atom() : 0;
        x_->XSendEvent(dpy_, dnd_source_, False, NoEventMask, &e);
        x_->XFlush(dpy_);
    }
    dnd_source_ = 0;
}

void X11Display::shutdown()
{
    if (!dpy_)
        return;
    if (g_x11 == this)
    {
        g_x11 = nullptr;
        dil::set_drag_out_host(nullptr);
    }
    if (g_screens_x11 == this)
    {
        g_screens_x11 = nullptr;
        dil::screen::set_window_screen_hooks(nullptr, nullptr);
    }
    if (esurface_)
        egl_.destroy_surface(esurface_);
    esurface_ = nullptr;
    egl_.destroy();
    if (xwin_)
        x_->XDestroyWindow(dpy_, xwin_);
    if (cmap_)
        x_->XFreeColormap(dpy_, cmap_);
    x_->XCloseDisplay(dpy_);
    dpy_ = nullptr;
}

// The pointer's shape over one of the app's windows. The core font's glyphs, which libXcursor swaps for the
// theme's where there is one.
void X11Display::show_cursor(Window& w, int dil_shape)
{
    if (dil_shape < 0 || dil_shape >= 22)
        dil_shape = 0;
    if (w.cursor == dil_shape)
        return;
    ::Window xw = &w == &win_ ? xwin_ : 0;
    for (X11Child* c : children_)
        if (&c->win == &w)
            xw = c->xw;
    if (!xw)
        return;
    w.cursor = dil_shape;
    // X11/cursorfont.h's numbers; -1: the parent's (the arrow).
    static const int glyph[22] = { -1, 114, 34, 150, 152, 116, 108, 12, 14, 52, -1, 116, 108, 60, 24, 92, 150,
                                   58, 52, -1, -1, -1 };
    Cursor& c = cursors_[dil_shape];
    if (!c && dil_shape == 10)   // BlankCursor: an empty bitmap
    {
        const char   none = 0;
        const Pixmap px   = x_->XCreateBitmapFromData(dpy_, root_, &none, 1, 1);
        XColor       col{};
        c = x_->XCreatePixmapCursor(dpy_, px, px, &col, &col, 0, 0);
        x_->XFreePixmap(dpy_, px);
    }
    else if (!c && glyph[dil_shape] >= 0)
        c = x_->XCreateFontCursor(dpy_, (unsigned)glyph[dil_shape]);
    x_->XDefineCursor(dpy_, xw, c);
    x_->XFlush(dpy_);
}

std::unique_ptr<Display> create_x11_display() { return std::unique_ptr<Display>(new X11Display); }

} // namespace lx
} // namespace desktop
} // namespace dil
