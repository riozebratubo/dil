// DIL platform support: the native Wayland backend.
//
// A Wayland client with no libwayland link: the protocol bindings are generated (dil/tools/linux/wl_scan.py)
// and call libwayland through dlopen (dil_wl.h). What it speaks:
//
//   xdg-shell                the toplevel, its configure/ack handshake, min size, maximise, full screen,
//                            the `suspended` state
//   xdg-decoration           server-side frames where the compositor offers them (KDE, wlroots) ...
//   libdecor (dlopen)        ... else the frame libdecor draws (GNOME), ...
//   (own title bar)          ... else DIL draws one itself (decision 10; stage L3 follow-up)
//   wp-fractional-scale-v1   the output's scale, 1.25 and 1.5 included, with wp-viewporter, so the
//                            buffer is the fractional size and text is drawn at its true size
//   wl_seat                  pointer (buttons 1-5, axis with value120 and axis_source), keyboard through
//                            xkbcommon with the compositor's repeat_info, compose and modifiers
//   wp-cursor-shape-v1       the pointer's cursor, else a wl_cursor theme
//   EGL on a wl_egl_window   desktop GL 3.3 core, or GLES 3
//
// Frames are paced by wl_surface.frame callbacks, so an animation never outruns the display and a
// hidden window draws nothing: can_draw() is false while the compositor has not asked for the next.

#include "dil/support/linux/dil_desktop_linux.h"
#include "dil/runtime/dil_local_path.h"

#include "dil/render/dil_font.h"
#include "dil/runtime/dil_text_edit.h"
#include "dil/support/dil_desktop.h"
#include "dil/support/dil_desktop_windows.h"

#include "dil/runtime/dil.h"
#include "dil/runtime/dil_log.h"
#include "dil/runtime/dil_screen.h"
#include "dil/support/linux/dil_dl_libs.h"
#include "dil/support/linux/dil_egl.h"
#include "dil/support/linux/dil_wl.h"

#include "dil_wl_protocols.h"

#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <poll.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

#include <algorithm>
#include <string>
#include <thread>
#include <vector>

#define LOGE(...) dil::log_error("wayland", __VA_ARGS__)
#define LOGI(...) dil::log_info("wayland", __VA_ARGS__)

namespace dil {
namespace desktop {
namespace lx {

namespace {

// evdev button codes (linux/input-event-codes.h).
constexpr uint32_t kBtnLeft = 0x110, kBtnRight = 0x111, kBtnMiddle = 0x112, kBtnSide = 0x113;

constexpr int kMaxCompositor = 6;
constexpr int kMaxSeat       = 8;

} // namespace

// DIL_FORCE_SCALE=1.25 (tests): the scale the compositor would have said, so the fractional path can be
// looked at without changing the desktop's own setting.
static int forced_scale120()
{
    const char* v = getenv("DIL_FORCE_SCALE");
    if (!v || !*v)
        return 0;
    const double d = atof(v);
    return d >= 0.5 && d <= 8.0 ? (int)(d * 120.0 + 0.5) : 0;
}

class WaylandDisplay;
void install_ime_hooks(WaylandDisplay* d);

class WaylandDisplay final : public Display
{
public:
    ~WaylandDisplay() override { shutdown(); }

    const char* name() const override { return "wayland"; }
    bool        open(const WindowSpec& spec) override;
    Window&     window() override { return win_; }
    int         fd() override { return fd_; }
    bool        prepare() override;
    void        dispatch(bool readable) override;
    void        cancel_prepare() override;
    int         repeat_timeout_ms() override;
    void        repeat_tick() override;
    void        set_title(const std::string& title) override;
    void        set_fullscreen(bool on) override;
    void        set_maximised(bool on) override;
    void        minimise() override;
    void        set_size_limits(int min_w, int min_h, int max_w, int max_h) override;
    void        show() override;
    void        stay_hidden() override;
    bool        shows() override { return !hidden_; }
    bool        make_current() override { return egl_.make_current(esurface_); }
    void        release_current() override
    {
        if (!egl_.make_current(nullptr))
            egl_.make_current(esurface_);
    }
    bool        renew_context() override;
    bool        swap() override;
    int         buffer_age() override;
    double      refresh_period() override;
    void        set_damage(const int* r) override;
    bool        swap_damage(const int* r) override;
    bool        native_handles(NativeHandles& h) override
    {
        h.kind    = 1;
        h.display = display_;
        h.surface = surface_;
        return display_ && surface_;
    }
    void        begin_present() override;
    bool        can_draw() override;
    bool        can_draw_for_input() override;
    void        set_keep_awake(bool) override {}
    std::string clipboard_text() override;
    void        set_clipboard_text(const std::string& text) override;
    std::vector<std::string> clipboard_types() override;
    std::string launch_token() override;
    bool clipboard_read(const std::string& mime, std::string& out) override;
    void clipboard_put(const std::vector<std::pair<std::string, std::string>>& items) override;
    std::vector<std::pair<std::string, std::string>> source_items_;   // what we offer beyond text (C5)
    void*       gl_proc(const char* n) override { return egl::get_proc(n); }
    int         titlebar_height() override { return csd_ ? csd_px() : 0; }
    void        draw_titlebar(dil::DrawList& dl, uint32_t bg) override;
    bool        csd_pointer(uint32_t serial, uint32_t button, bool down);   // true: the bar took it
    void        csd_motion();
    std::string portal_parent() override { return exported_handle_.empty() ? std::string() : "wayland:" + exported_handle_; }
    void        raise(const std::string& token) override;

    // ---- listener entry points (static trampolines below) ----
    void on_global(uint32_t name, const char* iface, uint32_t version);
    void on_global_remove(uint32_t name);
    void on_wm_ping(uint32_t serial) { xdg_wm_base_pong(wm_base_, serial); }
    void on_xdg_surface_configure(uint32_t serial);
    void on_toplevel_configure(int32_t w, int32_t h, wl_array* states);
    void on_toplevel_close() { win_.close_requested = true; }
    void on_preferred_scale(uint32_t scale120);
    void on_surface_enter(wl_output* out);
    void on_surface_leave(wl_output* out);
    void on_frame_done();
    void on_seat_caps(uint32_t caps);
    void on_pointer_enter(uint32_t serial, wl_surface* surf, double x, double y);
    void on_pointer_leave();
    void on_pointer_motion(double x, double y);
    void on_pointer_button(uint32_t serial, uint32_t button, uint32_t state);
    void on_pointer_axis(uint32_t axis, double value, bool discrete120, int32_t v120);
    void on_pointer_axis_source(uint32_t source) { axis_source_ = source; }
    void on_keyboard_keymap(uint32_t format, int fd, uint32_t size);
    void on_keyboard_enter(uint32_t serial, wl_surface* surf);
    // A Window asked forward (raise()) while no window of the app had the keyboard -- the windows a session
    // opens at the start, one of them the one used last: asked again once one has it (a compositor lets a
    // window come forward only for a token made with the keyboard's own serial).
    class WlChild* raise_wanted_ = nullptr;
    void           raise_wanted_now();
    void on_keyboard_leave();
    void on_keyboard_key(uint32_t serial, uint32_t time, uint32_t key, uint32_t state);
    void on_keyboard_modifiers(uint32_t dep, uint32_t lat, uint32_t lock, uint32_t group);
    void on_keyboard_repeat_info(int32_t rate, int32_t delay);
    void on_decoration_mode(uint32_t mode);
    void on_output_scale(wl_output* out, int32_t scale);
    // The screens there are.
    void on_output_geometry(wl_output* out, int32_t x, int32_t y, int32_t mm_w, const char* make, const char* model);
    void on_output_mode(wl_output* out, uint32_t flags, int32_t w, int32_t h, int32_t refresh_mhz);
    void on_output_name(wl_output* out, const char* name);
    void push_screens();
    int  screen_index_of(Window* w);
    // libdecor
    void on_frame_configure(libdecor_configuration* cfg);
    void on_frame_close() { win_.close_requested = true; }
    void on_frame_commit() { win_.wants_frame = true; }

    // Touch, the trackpad's gestures and the pen (stage L8).
    void on_touch_down(int32_t id, wl_surface* surf, double x, double y);
    void on_touch_motion(int32_t id, double x, double y);
    void on_touch_up(int32_t id);
    void on_touch_cancel();
    void on_pinch_begin();
    void on_pinch_update(double dx, double dy, double scale, double rotation);
    void on_pinch_end(bool cancelled);
    void on_swipe_begin(uint32_t fingers);
    void on_swipe_update(double dx, double dy);
    void on_swipe_end(bool cancelled);
    void on_tool_added(zwp_tablet_tool_v2* tool);
    void on_tool_proximity(bool in, wl_surface* surf = nullptr);
    void on_tool_down(bool down);
    void on_tool_motion(double x, double y);
    void on_tool_pressure(uint32_t p);
    void on_tool_frame();

    // The input method (text-input-v3).
    void on_ti_enter() { ti_focused_ = true; ti_sync(true); }
    void on_ti_leave() { ti_focused_ = false; ti_enabled_ = false; }
    void on_ti_preedit(const char* text) { ti_preedit_ = text ? text : ""; ti_preedit_set_ = true; }
    void on_ti_commit(const char* text) { ti_commit_ = text ? text : ""; ti_commit_set_ = true; }
    void on_ti_delete(uint32_t before, uint32_t after) { ti_del_before_ = before; ti_del_after_ = after; }
    void on_ti_done(uint32_t serial);
    void ime_show(TextInput& e);
    void ime_hide(TextInput& e);
    void ime_poll(TextInput& e);

    // The clipboard (wl_data_device).
    void on_data_offer(wl_data_offer* offer);
    void on_offer_mime(wl_data_offer* offer, const char* mime);
    void on_selection(wl_data_offer* offer);
    void on_source_send(const char* mime, int fd);
    void on_source_cancelled(wl_data_source* src);
    // Another app's drag over the main window.
    void on_dnd_enter(uint32_t serial, wl_surface* surf, double x, double y, wl_data_offer* offer);
    void on_dnd_motion(double x, double y);
    void on_dnd_leave();
    void on_dnd_drop();
    void dnd_answer(bool from_loop = false);
    void on_offer_actions(wl_data_offer* offer, uint32_t actions);
    void on_offer_action(wl_data_offer* offer, uint32_t action);
    void on_drag_action(uint32_t action) { drag_action_ = action; }
    void on_dnd_synced(wl_callback* cb);
    void dnd_read_keys();
    // Drops onto a Window element's window too: which of ours a
    // drag is over, and what it is to the runtime.
    Window*                 dnd_win_ = nullptr;
    std::string             dnd_own_mime_;      // ours back over us: a type it offers, never read
    const dil::WindowState* state_for(Window* w);
    wl_surface*             surface_for(Window* w);
    // An Automatic drag of ours going out.
    wl_data_source*         drag_src_ = nullptr;
    std::vector<std::pair<std::string, std::string>> drag_items_;
    void (*drag_ended_)(bool dropped) = nullptr;
    void (*drag_ended_action_)(int action) = nullptr;
    uint32_t drag_action_ = 0;   // the action the compositor says it would end with
    bool drag_out_start(const dil::DragOut& out);
    void on_drag_send(const char* mime, int fd);
    void on_drag_end(bool dropped, bool done);
    std::string read_offer(wl_data_offer* offer, const char* mime);

    void on_exported_handle(const char* h) { exported_handle_ = h ? h : ""; }

    // Windows of Window elements.
    std::unique_ptr<Child> create_child(const ChildSpec& spec) override;
    // Popups in windows of their own (2026-10-27): an xdg_popup of the window they were opened from, with no
    // grab -- keys stay with that window, as on Windows and the Mac -- placed by a positioner the compositor
    // slides back onto the screen. See-through round their content, where their shadow is drawn.
    bool popups() override;
    std::unique_ptr<Child> create_popup(const host::PopupSpec& spec) override;
    void place_popup(Child& c, const host::PopupSpec& spec) override;
    bool work_area(Child* owner, const dil::Rect* at, dil::Rect& out) override;
    // The xdg_surface of a window of ours (null: the main one), and its scale * 120.
    xdg_surface* xdg_surface_of(Child* owner);
    int          scale120_of(Child* owner);
    uint32_t     wm_base_version_ = 1;
    Window* window_for_surface(wl_surface* s);
    void    rescale_children();
    void    renew_children();
    int     scale120() const { return scale120_; }
    bool    fractional() const { return have_fractional_; }

    uint32_t last_pointer_serial = 0;

private:
    void shutdown();
    void apply_size(int logical_w, int logical_h);
    void update_buffer_geometry();
    // The cursor over the surface the pointer is on: DIL's frame edges, else what the window's screen asks for.
    void update_cursor();
    void apply_cursor(const char* name);
    void set_cursor_theme(const std::string& name, int size) override
    {
        cursor_theme_name_ = name;
        cursor_theme_size_ = size;
    }
    std::string cursor_theme_name_;
    int         cursor_theme_size_ = 0;
    void show_cursor(Window& w, int dil_shape) override
    {
        w.cursor = dil_shape;
        if (&w == ptr_win_)
            update_cursor();
    }
    int  integer_scale() const;
    void set_lifecycle_from_state();
    bool lifecycle_suspended_ = false;   // what set_lifecycle_from_state() said last

    // The connection.
    wl_display*  display_  = nullptr;
    int          fd_       = -1;
    bool         read_locked_ = false;
    wl_registry* registry_ = nullptr;
    wl_compositor* compositor_ = nullptr;
    uint32_t     compositor_version_ = 0;
    wl_shm*      shm_ = nullptr;
    xdg_wm_base* wm_base_ = nullptr;
    wl_seat*     seat_ = nullptr;
    wl_pointer*  pointer_ = nullptr;
    wl_keyboard* keyboard_ = nullptr;
    wp_viewporter* viewporter_ = nullptr;
    wp_fractional_scale_manager_v1* fractional_mgr_ = nullptr;
    wp_cursor_shape_manager_v1*     cursor_mgr_ = nullptr;
    wp_cursor_shape_device_v1*      cursor_dev_ = nullptr;
    zxdg_decoration_manager_v1*     deco_mgr_ = nullptr;
    xdg_activation_v1*              activation_ = nullptr;
    zxdg_exporter_v2*               exporter_ = nullptr;
    zxdg_exported_v2*               exported_ = nullptr;
    std::string                     exported_handle_;

    struct Out
    {
        wl_output*  o;
        int         scale = 1;
        uint32_t    global = 0;   // its registry name, for global_remove
        // What a screen is made of.
        std::string name, make, model;
        int         x = 0, y = 0, mode_w = 0, mode_h = 0, mm_w = 0;
        int         refresh_mhz = 0;   // the current mode's vertical refresh, in mHz (0: not said)
    };
    std::vector<Out>        outputs_;
    std::vector<wl_output*> entered_;

    // The window.
    wl_surface*  surface_ = nullptr;
    xdg_surface* xsurface_ = nullptr;
    xdg_toplevel* toplevel_ = nullptr;
    wp_viewport* viewport_ = nullptr;
    wp_fractional_scale_v1* fractional_ = nullptr;
    zxdg_toplevel_decoration_v1* deco_ = nullptr;
    wl_egl_window* egl_window_ = nullptr;
    egl::Surface*  esurface_ = nullptr;
    egl::Context   egl_;
    wl_callback*   frame_cb_ = nullptr;
    bool           frame_pending_ = false;
    bool           deferred_ = false;
    bool           early_ = false;   // a frame was committed past the pending callback (can_draw_for_input)
    // The integer buffer scale (no fractional-scale): what the window is drawn at, and what the surface
    // was last told. Told with the buffer drawn at it (begin_present()), never before: a commit in between
    // -- libdecor's, after a configure -- would pair the new scale with the old buffer, and a buffer whose
    // size is no multiple of its scale is a protocol error (invalid_size) that ends the connection.
    int            buffer_scale_want_ = 1, buffer_scale_set_ = 1;

    // libdecor.
    const dl::Libdecor* decor_lib_ = nullptr;
    libdecor*           decor_ctx_ = nullptr;
    libdecor_frame*     decor_frame_ = nullptr;
    int                 decor_fd_ = -1;

    // The state.
    Window       win_;
    Window*      ptr_win_ = &win_;      // the window the pointer is over
    Window*      kb_win_  = &win_;      // the window with the keyboard
    std::vector<class WlChild*> children_;
    std::vector<class WlChild*> popup_stack_;   // the popups with a role, bottom first
    friend class WlChild;
    Window&      pw() { return *ptr_win_; }
    WindowSpec   spec_;
    std::string  title_;
    bool         give_role();
    void         export_toplevel();
    bool         hidden_ = false;          // not shown yet: no buffer is given to the surface
    int          scale120_ = 120;        // fractional-scale's, or the integer scale * 120
    bool         have_fractional_ = false;
    bool         first_configure_ = false;
    int          configure_w_ = 0, configure_h_ = 0;   // logical, 0: our own choice
    uint32_t     toplevel_state_ = 0;                  // bit per xdg_toplevel_state
    bool         server_decorated_ = false;
    // DIL's own title bar.
    bool         csd_ = false;
    int          csd_hover_ = -1;          // 0 close, 1 maximise, 2 minimise, -1 none
    double       csd_last_click_ = -1.0;
    uint32_t     csd_pressed_ = 0;         // the buttons whose press the bar took (bit: evdev code & 31)
    bool         ptr_foreign_ = false;     // the pointer is on a surface not ours (libdecor's frame)
    bool         ptr_on_surface_ = false;  // ...or on one of ours
    uint32_t     ptr_enter_serial_ = 0;    // what setting the cursor takes
    std::string  cursor_shown_;            // the name last set since the enter
    int          csd_px() const { return (int)(34.0f * win_.scale + 0.5f); }
    int          csd_button_at(float x, float y) const;
    uint32_t     csd_edges(float x, float y) const;
    int          floating_w_ = 0, floating_h_ = 0;     // the size to return to
    // set_size_limits()'s, logical px, 0 for none: the floating size is kept inside them.
    int          limit_min_w_ = 0, limit_min_h_ = 0, limit_max_w_ = 0, limit_max_h_ = 0;
    void         clamp_to_limits(int& w, int& h) const;
    uint32_t     axis_source_ = 0;
    bool         axis_stopped_[2] = {};

    // The keyboard.
    Keyboard     kbd_;
    int32_t      repeat_rate_ = 25, repeat_delay_ = 600;
    bool         leave_pending_ = false;
    int          repeat_code_ = -1;
    double       repeat_next_ = 0.0;
    uint32_t     keyboard_serial_ = 0;
    void ti_sync(bool force);

    // Touch, gestures, pen.
    wl_touch*                      touch_ = nullptr;
    zwp_pointer_gestures_v1*       gestures_ = nullptr;
    zwp_pointer_gesture_pinch_v1*  pinch_ = nullptr;
    zwp_pointer_gesture_swipe_v1*  swipe_ = nullptr;
    zwp_tablet_manager_v2*         tablet_mgr_ = nullptr;
    zwp_tablet_seat_v2*            tablet_seat_ = nullptr;
    // The contacts down: DIL's id, the window the touch went down on (all its
    // motion and its release belong to that surface) and where it last was --
    // wl_touch.up carries no position (review 2026-11-04: the release went to
    // the mouse's last position in the main window, so a tap on a button
    // released off it, and a touch in a Window's or popup's surface was read
    // in the main window's).
    struct Touch
    {
        int     did = 0;
        Window* win = nullptr;
        float   x = 0.0f, y = 0.0f;
    };
    std::vector<Touch>             touches_;
    Touch*                         touch_of(int did)
    {
        for (Touch& t : touches_)
            if (t.did == did)
                return &t;
        return nullptr;
    }
    bool   pinch_on_ = false;
    // The window a pinch, a swipe or the pen began over: the pointer's then, as the touches keep theirs.
    Window* pinch_win_ = &win_;
    Window* pen_win_   = &win_;
    float  pinch_cx_ = 0, pinch_cy_ = 0, pinch_dx_ = 0, pinch_dy_ = 0;
    double pinch_angle_ = 0;   // degrees: the protocol's rotation is each update's change, summed here
    float  pinch_ox_ = 0, pinch_oy_ = 0;   // the last half-spread: the release is where the points were
    int    swipe_fingers_ = 0;
    double swipe_dx_ = 0, swipe_dy_ = 0;
    bool   pen_in_ = false, pen_down_ = false, pen_pressed_ = false;
    float  pen_x_ = 0, pen_y_ = 0, pen_pressure_ = 1.0f;

    // The input method.
    zwp_text_input_manager_v3* ti_mgr_ = nullptr;
    zwp_text_input_v3*         ti_     = nullptr;
    TextInput*  ime_target_ = nullptr;
    bool        ti_focused_ = false;      // the compositor gave the surface text-input focus
    bool        ti_enabled_ = false;
    uint32_t    ti_serial_  = 0;          // commits sent
    std::string ti_preedit_, ti_commit_;
    bool        ti_preedit_set_ = false, ti_commit_set_ = false;
    uint32_t    ti_del_before_ = 0, ti_del_after_ = 0;
    std::string ti_sent_text_;            // what was last told, so a frame sends only changes
    int         ti_sent_cursor_ = -1, ti_sent_anchor_ = -1;
    int         ti_sent_x_ = -1, ti_sent_y_ = -1, ti_sent_h_ = -1;

    // The clipboard.
    wl_data_device_manager* data_mgr_ = nullptr;
    wl_data_device*         data_dev_ = nullptr;
    struct OfferInfo
    {
        wl_data_offer*           offer;
        std::vector<std::string> mimes;
        uint32_t                 actions = 0;   // what its source allows (wl_data_offer.source_actions)
    };
    std::vector<OfferInfo> offers_;        // announced, not yet the selection (or no longer)
    wl_data_offer*         selection_ = nullptr;
    // The drag over the main window, if one is: its offer, what it carries, where it is (px).
    wl_data_offer*         dnd_offer_  = nullptr;
    uint32_t               dnd_serial_ = 0;
    const char*            dnd_mime_   = nullptr;   // what a drop would read: uri-list or text
    dil::Vec2              dnd_at_{ 0.0f, 0.0f };
    // The keys held during the drag, as far as the compositor's choice of action tells (see dnd_answer()),
    // what was last said to it, and an answer put off until the frame has heard of new keys.
    int                    dnd_mods_ = 0;
    int                    dnd_supported_ = 1;
    uint32_t               dnd_mine_ = ~0u, dnd_pref_ = ~0u;
    bool                   dnd_wait_ = false;
    uint32_t               dnd_action_ = 0;        // the compositor's choice, as last said
    wl_callback*           dnd_sync_   = nullptr;  // ...not yet by what we last said
    wl_data_source*        source_    = nullptr;   // ours, while we own the clipboard
    std::string            source_text_;
    uint32_t               input_serial_ = 0;      // the latest key or button serial: set_selection needs one

    // cursor fallback
    wl_cursor_theme* cursor_theme_ = nullptr;
    wl_surface*  cursor_surface_ = nullptr;
};

//-----------------------------------------------------------------------------
// Listener trampolines
//-----------------------------------------------------------------------------

namespace {

WaylandDisplay* D(void* p) { return static_cast<WaylandDisplay*>(p); }

const wl_registry_listener kRegistry = {
    [](void* d, wl_registry*, uint32_t name, const char* iface, uint32_t ver) { D(d)->on_global(name, iface, ver); },
    [](void* d, wl_registry*, uint32_t name) { D(d)->on_global_remove(name); },
};

const xdg_wm_base_listener kWmBase = {
    [](void* d, xdg_wm_base*, uint32_t serial) { D(d)->on_wm_ping(serial); },
};

const xdg_surface_listener kXdgSurface = {
    [](void* d, xdg_surface*, uint32_t serial) { D(d)->on_xdg_surface_configure(serial); },
};

const xdg_toplevel_listener kToplevel = {
    [](void* d, xdg_toplevel*, int32_t w, int32_t h, wl_array* states) { D(d)->on_toplevel_configure(w, h, states); },
    [](void* d, xdg_toplevel*) { D(d)->on_toplevel_close(); },
    [](void*, xdg_toplevel*, int32_t, int32_t) {},   // configure_bounds
    [](void*, xdg_toplevel*, wl_array*) {},          // wm_capabilities
};

const zxdg_toplevel_decoration_v1_listener kDecoration = {
    [](void* d, zxdg_toplevel_decoration_v1*, uint32_t mode) { D(d)->on_decoration_mode(mode); },
};

const wp_fractional_scale_v1_listener kFractional = {
    [](void* d, wp_fractional_scale_v1*, uint32_t scale) { D(d)->on_preferred_scale(scale); },
};

const wl_surface_listener kSurface = {
    [](void* d, wl_surface*, wl_output* o) { D(d)->on_surface_enter(o); },
    [](void* d, wl_surface*, wl_output* o) { D(d)->on_surface_leave(o); },
    [](void*, wl_surface*, int32_t) {},   // preferred_buffer_scale: handled through the outputs
    [](void*, wl_surface*, uint32_t) {},  // preferred_buffer_transform
};

const wl_output_listener kOutput = {
    [](void* d, wl_output* o, int32_t x, int32_t y, int32_t mm_w, int32_t, int32_t, const char* make, const char* model,
       int32_t) { D(d)->on_output_geometry(o, x, y, mm_w, make, model); },
    [](void* d, wl_output* o, uint32_t flags, int32_t w, int32_t h, int32_t refresh) {
        D(d)->on_output_mode(o, flags, w, h, refresh);
    },
    [](void* d, wl_output*) { D(d)->push_screens(); },   // done
    [](void* d, wl_output* o, int32_t s) { D(d)->on_output_scale(o, s); },
    [](void* d, wl_output* o, const char* name) { D(d)->on_output_name(o, name); },
    [](void*, wl_output*, const char*) {},
};

const wl_callback_listener kFrame = {
    [](void* d, wl_callback* cb, uint32_t) {
        wl_callback_destroy(cb);
        D(d)->on_frame_done();
    },
};

const zxdg_exported_v2_listener kExported = {
    [](void* d, zxdg_exported_v2*, const char* handle) { D(d)->on_exported_handle(handle); },
};

const wl_data_offer_listener kDataOffer = {
    [](void* d, wl_data_offer* o, const char* mime) { D(d)->on_offer_mime(o, mime); },
    [](void* d, wl_data_offer* o, uint32_t actions) { D(d)->on_offer_actions(o, actions); },
    [](void* d, wl_data_offer* o, uint32_t action) { D(d)->on_offer_action(o, action); },
};

// The compositor has heard what we last said of a drag's actions, and has said its choice by it.
const wl_callback_listener kDndSync = {
    [](void* d, wl_callback* cb, uint32_t) { D(d)->on_dnd_synced(cb); },
};

const wl_data_device_listener kDataDevice = {
    [](void* d, wl_data_device*, wl_data_offer* o) { D(d)->on_data_offer(o); },
    [](void* d, wl_data_device*, uint32_t serial, wl_surface* s, wl_fixed_t x, wl_fixed_t y, wl_data_offer* o) {
        D(d)->on_dnd_enter(serial, s, wl_fixed_to_double(x), wl_fixed_to_double(y), o);
    },
    [](void* d, wl_data_device*) { D(d)->on_dnd_leave(); },
    [](void* d, wl_data_device*, uint32_t, wl_fixed_t x, wl_fixed_t y) {
        D(d)->on_dnd_motion(wl_fixed_to_double(x), wl_fixed_to_double(y));
    },
    [](void* d, wl_data_device*) { D(d)->on_dnd_drop(); },
    [](void* d, wl_data_device*, wl_data_offer* o) { D(d)->on_selection(o); },
};

const wl_data_source_listener kDataSource = {
    [](void*, wl_data_source*, const char*) {},   // target
    [](void* d, wl_data_source*, const char* mime, int32_t fd) { D(d)->on_source_send(mime, fd); },
    [](void* d, wl_data_source* s) { D(d)->on_source_cancelled(s); },
    [](void*, wl_data_source*) {},                // dnd_drop_performed
    [](void*, wl_data_source*) {},                // dnd_finished
    [](void*, wl_data_source*, uint32_t) {},      // action
};

// The source of an Automatic drag of ours: let go over
// someone who took it is a drop, cancelled before that is none; it is let go
// of once finished or cancelled, having answered every send by then.
const wl_data_source_listener kDragSource = {
    [](void*, wl_data_source*, const char*) {},   // target
    [](void* d, wl_data_source*, const char* mime, int32_t fd) { D(d)->on_drag_send(mime, fd); },
    [](void* d, wl_data_source*) { D(d)->on_drag_end(false, true); },   // cancelled
    [](void* d, wl_data_source*) { D(d)->on_drag_end(true, false); },   // dnd_drop_performed
    [](void* d, wl_data_source*) { D(d)->on_drag_end(true, true); },    // dnd_finished
    [](void* d, wl_data_source*, uint32_t action) { D(d)->on_drag_action(action); },
};

// The display whose seat carries Automatic drags out.
WaylandDisplay* g_wl = nullptr;
bool wl_drag_out(const dil::DragOut& out) { return g_wl && g_wl->drag_out_start(out); }

const wl_touch_listener kTouch = {
    [](void* d, wl_touch*, uint32_t, uint32_t, wl_surface* s, int32_t id, wl_fixed_t x, wl_fixed_t y) {
        D(d)->on_touch_down(id, s, wl_fixed_to_double(x), wl_fixed_to_double(y));
    },
    [](void* d, wl_touch*, uint32_t, uint32_t, int32_t id) { D(d)->on_touch_up(id); },
    [](void* d, wl_touch*, uint32_t, int32_t id, wl_fixed_t x, wl_fixed_t y) {
        D(d)->on_touch_motion(id, wl_fixed_to_double(x), wl_fixed_to_double(y));
    },
    [](void*, wl_touch*) {},   // frame
    [](void* d, wl_touch*) { D(d)->on_touch_cancel(); },
    [](void*, wl_touch*, int32_t, wl_fixed_t, wl_fixed_t) {},   // shape
    [](void*, wl_touch*, int32_t, wl_fixed_t) {},               // orientation
};

const zwp_pointer_gesture_pinch_v1_listener kPinch = {
    [](void* d, zwp_pointer_gesture_pinch_v1*, uint32_t, uint32_t, wl_surface*, uint32_t) { D(d)->on_pinch_begin(); },
    [](void* d, zwp_pointer_gesture_pinch_v1*, uint32_t, wl_fixed_t dx, wl_fixed_t dy, wl_fixed_t scale, wl_fixed_t rot) {
        D(d)->on_pinch_update(wl_fixed_to_double(dx), wl_fixed_to_double(dy), wl_fixed_to_double(scale),
                              wl_fixed_to_double(rot));
    },
    [](void* d, zwp_pointer_gesture_pinch_v1*, uint32_t, uint32_t, int32_t cancelled) { D(d)->on_pinch_end(cancelled != 0); },
};

const zwp_pointer_gesture_swipe_v1_listener kSwipe = {
    [](void* d, zwp_pointer_gesture_swipe_v1*, uint32_t, uint32_t, wl_surface*, uint32_t fingers) { D(d)->on_swipe_begin(fingers); },
    [](void* d, zwp_pointer_gesture_swipe_v1*, uint32_t, wl_fixed_t dx, wl_fixed_t dy) {
        D(d)->on_swipe_update(wl_fixed_to_double(dx), wl_fixed_to_double(dy));
    },
    [](void* d, zwp_pointer_gesture_swipe_v1*, uint32_t, uint32_t, int32_t cancelled) { D(d)->on_swipe_end(cancelled != 0); },
};

const zwp_tablet_tool_v2_listener kTool = {
    [](void*, zwp_tablet_tool_v2*, uint32_t) {},                 // type
    [](void*, zwp_tablet_tool_v2*, uint32_t, uint32_t) {},       // hardware_serial
    [](void*, zwp_tablet_tool_v2*, uint32_t, uint32_t) {},       // hardware_id_wacom
    [](void*, zwp_tablet_tool_v2*, uint32_t) {},                 // capability
    [](void*, zwp_tablet_tool_v2*) {},                           // done
    [](void*, zwp_tablet_tool_v2*) {},                           // removed
    [](void* d, zwp_tablet_tool_v2*, uint32_t, zwp_tablet_v2*, wl_surface* s) { D(d)->on_tool_proximity(true, s); },
    [](void* d, zwp_tablet_tool_v2*) { D(d)->on_tool_proximity(false); },
    [](void* d, zwp_tablet_tool_v2*, uint32_t) { D(d)->on_tool_down(true); },
    [](void* d, zwp_tablet_tool_v2*) { D(d)->on_tool_down(false); },
    [](void* d, zwp_tablet_tool_v2*, wl_fixed_t x, wl_fixed_t y) { D(d)->on_tool_motion(wl_fixed_to_double(x), wl_fixed_to_double(y)); },
    [](void* d, zwp_tablet_tool_v2*, uint32_t p) { D(d)->on_tool_pressure(p); },
    [](void*, zwp_tablet_tool_v2*, uint32_t) {},                 // distance
    [](void*, zwp_tablet_tool_v2*, wl_fixed_t, wl_fixed_t) {},   // tilt
    [](void*, zwp_tablet_tool_v2*, wl_fixed_t) {},               // rotation
    [](void*, zwp_tablet_tool_v2*, int32_t) {},                  // slider
    [](void*, zwp_tablet_tool_v2*, wl_fixed_t, int32_t) {},      // wheel
    [](void*, zwp_tablet_tool_v2*, uint32_t, uint32_t, uint32_t) {},   // button
    [](void* d, zwp_tablet_tool_v2*, uint32_t) { D(d)->on_tool_frame(); },
};

const zwp_tablet_seat_v2_listener kTabletSeat = {
    [](void*, zwp_tablet_seat_v2*, zwp_tablet_v2*) {},
    [](void* d, zwp_tablet_seat_v2*, zwp_tablet_tool_v2* t) { D(d)->on_tool_added(t); },
    [](void*, zwp_tablet_seat_v2*, zwp_tablet_pad_v2*) {},
};

const zwp_text_input_v3_listener kTextInput = {
    [](void* d, zwp_text_input_v3*, wl_surface*) { D(d)->on_ti_enter(); },
    [](void* d, zwp_text_input_v3*, wl_surface*) { D(d)->on_ti_leave(); },
    [](void* d, zwp_text_input_v3*, const char* t, int32_t, int32_t) { D(d)->on_ti_preedit(t); },
    [](void* d, zwp_text_input_v3*, const char* t) { D(d)->on_ti_commit(t); },
    [](void* d, zwp_text_input_v3*, uint32_t b, uint32_t a) { D(d)->on_ti_delete(b, a); },
    [](void* d, zwp_text_input_v3*, uint32_t serial) { D(d)->on_ti_done(serial); },
    [](void*, zwp_text_input_v3*, uint32_t, uint32_t) {},                // action
    [](void*, zwp_text_input_v3*, const char*) {},                       // language
    [](void*, zwp_text_input_v3*, uint32_t, uint32_t, uint32_t) {},      // preedit_hint
};

const wl_seat_listener kSeat = {
    [](void* d, wl_seat*, uint32_t caps) { D(d)->on_seat_caps(caps); },
    [](void*, wl_seat*, const char*) {},
};

const wl_pointer_listener kPointer = {
    [](void* d, wl_pointer*, uint32_t serial, wl_surface* surf, wl_fixed_t x, wl_fixed_t y) {
        D(d)->on_pointer_enter(serial, surf, wl_fixed_to_double(x), wl_fixed_to_double(y));
    },
    [](void* d, wl_pointer*, uint32_t, wl_surface*) { D(d)->on_pointer_leave(); },
    [](void* d, wl_pointer*, uint32_t, wl_fixed_t x, wl_fixed_t y) {
        D(d)->on_pointer_motion(wl_fixed_to_double(x), wl_fixed_to_double(y));
    },
    [](void* d, wl_pointer*, uint32_t serial, uint32_t, uint32_t button, uint32_t state) {
        D(d)->on_pointer_button(serial, button, state);
    },
    [](void* d, wl_pointer*, uint32_t, uint32_t axis, wl_fixed_t v) {
        D(d)->on_pointer_axis(axis, wl_fixed_to_double(v), false, 0);
    },
    [](void*, wl_pointer*) {},   // frame
    [](void* d, wl_pointer*, uint32_t src) { D(d)->on_pointer_axis_source(src); },
    [](void*, wl_pointer*, uint32_t, uint32_t) {},   // axis_stop
    [](void*, wl_pointer*, uint32_t, int32_t) {},    // axis_discrete (superseded by value120)
    [](void* d, wl_pointer*, uint32_t axis, int32_t v120) { D(d)->on_pointer_axis(axis, 0.0, true, v120); },
    [](void*, wl_pointer*, uint32_t, uint32_t) {},   // axis_relative_direction
    [](void*, wl_pointer*, wl_fixed_t, wl_fixed_t) {},   // warp
};

const wl_keyboard_listener kKeyboard = {
    [](void* d, wl_keyboard*, uint32_t fmt, int32_t fd, uint32_t size) { D(d)->on_keyboard_keymap(fmt, fd, size); },
    [](void* d, wl_keyboard*, uint32_t serial, wl_surface* surf, wl_array*) { D(d)->on_keyboard_enter(serial, surf); },
    [](void* d, wl_keyboard*, uint32_t, wl_surface*) { D(d)->on_keyboard_leave(); },
    [](void* d, wl_keyboard*, uint32_t serial, uint32_t time, uint32_t key, uint32_t state) {
        D(d)->on_keyboard_key(serial, time, key, state);
    },
    [](void* d, wl_keyboard*, uint32_t, uint32_t dep, uint32_t lat, uint32_t lock, uint32_t group) {
        D(d)->on_keyboard_modifiers(dep, lat, lock, group);
    },
    [](void* d, wl_keyboard*, int32_t rate, int32_t delay) { D(d)->on_keyboard_repeat_info(rate, delay); },
};

// libdecor's.
void decor_error(libdecor*, libdecor_error, const char* message)
{
    dil::log_error("wayland", "libdecor: %s", message ? message : "error");
}
libdecor_interface g_decor_iface = { &decor_error, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr };

libdecor_frame_interface g_frame_iface = {
    [](libdecor_frame*, libdecor_configuration* cfg, void* d) { D(d)->on_frame_configure(cfg); },
    [](libdecor_frame*, void* d) { D(d)->on_frame_close(); },
    [](libdecor_frame*, void* d) { D(d)->on_frame_commit(); },
    [](libdecor_frame*, const char*, void*) {},
    nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr,
};

} // namespace

//-----------------------------------------------------------------------------
// Registry
//-----------------------------------------------------------------------------

void WaylandDisplay::on_global(uint32_t name, const char* iface, uint32_t version)
{
    // DIL_WL_SKIP=zxdg_exporter_v2,zwp_text_input_manager_v3 (tests): globals not to bind, to find which one a
    // compositor misbehaves with.
    if (const char* skip = getenv("DIL_WL_SKIP"))
    {
        const size_t n = strlen(iface);
        for (const char* p = strstr(skip, iface); p; p = strstr(p + 1, iface))
            if ((p == skip || p[-1] == ',') && (p[n] == ',' || p[n] == 0))
                return;
    }
    auto bind = [&](const wl_interface& i, uint32_t want) {
        return wl_registry_bind(registry_, name, &i, std::min(version, want));
    };
    if (!strcmp(iface, "wl_compositor"))
    {
        compositor_ = (wl_compositor*)bind(wl_compositor_interface, kMaxCompositor);
        compositor_version_ = std::min<uint32_t>(version, kMaxCompositor);
    }
    else if (!strcmp(iface, "wl_shm"))
        shm_ = (wl_shm*)bind(wl_shm_interface, 1);
    else if (!strcmp(iface, "xdg_wm_base"))
    {
        wm_base_ = (xdg_wm_base*)bind(xdg_wm_base_interface, 5);
        wm_base_version_ = std::min<uint32_t>(version, 5);
        xdg_wm_base_add_listener(wm_base_, &kWmBase, this);
    }
    else if (!strcmp(iface, "wl_seat") && !seat_)
    {
        seat_ = (wl_seat*)bind(wl_seat_interface, kMaxSeat);
        wl_seat_add_listener(seat_, &kSeat, this);
    }
    else if (!strcmp(iface, "wl_output"))
    {
        wl_output* o = (wl_output*)bind(wl_output_interface, 4);   // 4: its name
        wl_output_add_listener(o, &kOutput, this);
        outputs_.push_back({ o, 1 });
        outputs_.back().global = name;
    }
    else if (!strcmp(iface, "wp_viewporter"))
        viewporter_ = (wp_viewporter*)bind(wp_viewporter_interface, 1);
    else if (!strcmp(iface, "wp_fractional_scale_manager_v1"))
        fractional_mgr_ = (wp_fractional_scale_manager_v1*)bind(wp_fractional_scale_manager_v1_interface, 1);
    else if (!strcmp(iface, "wp_cursor_shape_manager_v1"))
        cursor_mgr_ = (wp_cursor_shape_manager_v1*)bind(wp_cursor_shape_manager_v1_interface, 1);
    else if (!strcmp(iface, "zxdg_decoration_manager_v1"))
        deco_mgr_ = (zxdg_decoration_manager_v1*)bind(zxdg_decoration_manager_v1_interface, 1);
    else if (!strcmp(iface, "zxdg_exporter_v2") && getenv("DIL_WL_EXPORT") && *getenv("DIL_WL_EXPORT") == '1')
        // Off unless asked for: GNOME 46's mutter frees an exported toplevel's surface before the export when a
        // client goes away without destroying it (a crash, a kill), then touches it -- and takes the whole
        // session down (gnome-shell SIGSEGV in meta_xdg_exported_destroy). Without it the file dialogs are
        // simply not parented to the window.
        exporter_ = (zxdg_exporter_v2*)bind(zxdg_exporter_v2_interface, 1);
    else if (!strcmp(iface, "zwp_pointer_gestures_v1"))
        gestures_ = (zwp_pointer_gestures_v1*)bind(zwp_pointer_gestures_v1_interface, 1);
    else if (!strcmp(iface, "zwp_tablet_manager_v2"))
        tablet_mgr_ = (zwp_tablet_manager_v2*)bind(zwp_tablet_manager_v2_interface, 1);
    else if (!strcmp(iface, "zwp_text_input_manager_v3"))
        ti_mgr_ = (zwp_text_input_manager_v3*)bind(zwp_text_input_manager_v3_interface, 1);
    else if (!strcmp(iface, "wl_data_device_manager"))
        data_mgr_ = (wl_data_device_manager*)bind(wl_data_device_manager_interface, 3);
    else if (!strcmp(iface, "xdg_activation_v1"))
        activation_ = (xdg_activation_v1*)bind(xdg_activation_v1_interface, 1);
}

//-----------------------------------------------------------------------------
// Opening
//-----------------------------------------------------------------------------

bool WaylandDisplay::open(const WindowSpec& spec)
{
    spec_   = spec;
    hidden_ = spec.hidden;
    title_  = spec.title;
    if (!wl::load())
        return false;
    const dl::WaylandClient& w = wl::lib();
    display_ = w.wl_display_connect(nullptr);
    if (!display_)
    {
        LOGI("cannot connect to the Wayland display (WAYLAND_DISPLAY=%s)", getenv("WAYLAND_DISPLAY") ? getenv("WAYLAND_DISPLAY") : "");
        return false;
    }
    fd_ = w.wl_display_get_fd(display_);

    // wl_display_get_registry: opcode 1 of wl_display.
    registry_ = wl_display_get_registry(display_);
    wl_registry_add_listener(registry_, &kRegistry, this);
    w.wl_display_roundtrip(display_);
    w.wl_display_roundtrip(display_);   // the globals' own events: outputs, seat capabilities

    if (!compositor_ || !wm_base_)
    {
        LOGE("the compositor offers no %s", !compositor_ ? "wl_compositor" : "xdg_wm_base");
        return false;
    }
    have_fractional_ = fractional_mgr_ && viewporter_;
    if (tablet_mgr_ && seat_)
    {
        tablet_seat_ = zwp_tablet_manager_v2_get_tablet_seat(tablet_mgr_, seat_);
        zwp_tablet_seat_v2_add_listener(tablet_seat_, &kTabletSeat, this);
    }
    if (ti_mgr_ && seat_)
    {
        ti_ = zwp_text_input_manager_v3_get_text_input(ti_mgr_, seat_);
        zwp_text_input_v3_add_listener(ti_, &kTextInput, this);
        install_ime_hooks(this);
    }
    if (data_mgr_ && seat_)
    {
        data_dev_ = wl_data_device_manager_get_data_device(data_mgr_, seat_);
        wl_data_device_add_listener(data_dev_, &kDataDevice, this);
        g_wl = this;
        dil::set_drag_out_host(&wl_drag_out);
    }

    // The scale before the first configure: the largest output's, until the compositor says.
    int s = 1;
    for (const Out& o : outputs_)
        s = std::max(s, o.scale);
    scale120_ = s * 120;
    if (const int f = forced_scale120())
        scale120_ = f;

    surface_ = wl_compositor_create_surface(compositor_);
    wl_surface_add_listener(surface_, &kSurface, this);
    if (have_fractional_)
    {
        viewport_   = wp_viewporter_get_viewport(viewporter_, surface_);
        fractional_ = wp_fractional_scale_manager_v1_get_fractional_scale(fractional_mgr_, surface_);
        wp_fractional_scale_v1_add_listener(fractional_, &kFractional, this);
    }

    kbd_.set_default_keymap();   // until the compositor's own arrives

    // The window frame: the compositor's (xdg-decoration), else libdecor's, else none.
    const char* force = getenv("DIL_DECORATIONS");   // "server" | "libdecor" | "none" (tests)
    const bool want_server = deco_mgr_ && (!force || !strcmp(force, "server"));
    if (!want_server && (!force || !strcmp(force, "libdecor")))
    {
        decor_lib_ = &dl::Libdecor::get();
        if (decor_lib_->ok)
        {
            decor_ctx_ = decor_lib_->libdecor_new(display_, &g_decor_iface);
            if (decor_ctx_)
            {
                decor_fd_ = decor_lib_->libdecor_get_fd(decor_ctx_);
            }
        }
    }

    const int w0 = std::max(1, spec.width), h0 = std::max(1, spec.height);
    configure_w_ = w0;
    configure_h_ = h0;

    if (!give_role())
        return false;

    // The launcher's activation token (GNOME's shell, a file manager, a terminal that has one): given to
    // the compositor for this window before its first frame, so it counts as asked for by the user and
    // comes to the front however long the app took to start. Used once and then removed, so what the
    // app starts itself does not carry it.
    {
        const char* tok = getenv("XDG_ACTIVATION_TOKEN");
        if (!tok || !*tok)
            tok = getenv("DESKTOP_STARTUP_ID");
        if (tok && *tok && activation_)
        {
            xdg_activation_v1_activate(activation_, tok, surface_);
            LOGI("window activated with the launcher's token");
        }
        unsetenv("XDG_ACTIVATION_TOKEN");
        unsetenv("DESKTOP_STARTUP_ID");
    }

    // The graphics: EGL on the Wayland display, a window of the first configure's size.
    if (!egl_.create(egl::Platform::Wayland, display_))
        return false;
    const dl::WaylandEgl& we = dl::WaylandEgl::get();
    if (!we.ok)
    {
        LOGE("libwayland-egl is missing");
        return false;
    }
    update_buffer_geometry();
    egl_window_ = we.wl_egl_window_create((struct wl_surface*)surface_, std::max(1, win_.fb_w), std::max(1, win_.fb_h));
    if (!egl_window_)
        return false;
    esurface_ = egl_.create_window(egl_window_);
    if (!esurface_)
        return false;
    egl_.make_current(esurface_);
    egl_.set_swap_interval(0);   // paced by frame callbacks
    // A handle other processes can parent their windows to: the file chooser portal's dialog sits over this one.
    export_toplevel();
    LOGI("scale %.2f (%s), window %dx%d logical, %dx%d px", (double)scale120_ / 120.0,
         have_fractional_ ? "fractional" : "integer", win_.logical_w, win_.logical_h, win_.fb_w, win_.fb_h);
    return true;
}

// The surface made a window of the desktop's: an xdg_toplevel, libdecor's or our own, and its first
// configure waited for. In open(), and again in show() for a window that stay_hidden() took it from.
bool WaylandDisplay::give_role()
{
    // (Again: what was configured before stays so for the Windows made meanwhile, whatever comes of this.)
    const bool again = first_configure_;
    first_configure_ = false;
    const char* force       = getenv("DIL_DECORATIONS");   // as in open()
    const bool  want_server = deco_mgr_ && (!force || !strcmp(force, "server"));
    if (decor_ctx_)
    {
        decor_frame_ = decor_lib_->libdecor_decorate(decor_ctx_, (struct wl_surface*)surface_, &g_frame_iface, this);
        if (!decor_frame_)
        {
            LOGE("libdecor refused the surface");
            return false;
        }
        decor_lib_->libdecor_frame_set_title(decor_frame_, spec_.title.c_str());
        decor_lib_->libdecor_frame_set_app_id(decor_frame_, spec_.app_id.c_str());
        if (spec_.min_w > 0 && spec_.min_h > 0)
            decor_lib_->libdecor_frame_set_min_content_size(decor_frame_, spec_.min_w, spec_.min_h);
        if (spec_.maximised)
            decor_lib_->libdecor_frame_set_maximized(decor_frame_);
        decor_lib_->libdecor_frame_map(decor_frame_);
        // The first configure arrives through libdecor's own dispatch.
        for (int i = 0; i < 50 && !first_configure_; ++i)
        {
            wl::lib().wl_display_roundtrip(display_);
            decor_lib_->libdecor_dispatch(decor_ctx_, 0);
        }
        LOGI("window frame: libdecor");
    }
    else
    {
        xsurface_ = xdg_wm_base_get_xdg_surface(wm_base_, surface_);
        xdg_surface_add_listener(xsurface_, &kXdgSurface, this);
        toplevel_ = xdg_surface_get_toplevel(xsurface_);
        xdg_toplevel_add_listener(toplevel_, &kToplevel, this);
        xdg_toplevel_set_title(toplevel_, spec_.title.c_str());
        xdg_toplevel_set_app_id(toplevel_, spec_.app_id.c_str());
        if (spec_.min_w > 0 && spec_.min_h > 0)
            xdg_toplevel_set_min_size(toplevel_, spec_.min_w, spec_.min_h);
        if (spec_.maximised)
            xdg_toplevel_set_maximized(toplevel_);
        if (want_server)
        {
            deco_ = zxdg_decoration_manager_v1_get_toplevel_decoration(deco_mgr_, toplevel_);
            zxdg_toplevel_decoration_v1_add_listener(deco_, &kDecoration, this);
            zxdg_toplevel_decoration_v1_set_mode(deco_, ZXDG_TOPLEVEL_DECORATION_V1_MODE_SERVER_SIDE);
            server_decorated_ = true;
        }
        wl_surface_commit(surface_);   // asks for the first configure
        for (int i = 0; i < 50 && !first_configure_; ++i)
            wl::lib().wl_display_roundtrip(display_);
        csd_ = !server_decorated_ && !(force && !strcmp(force, "none"));
        LOGI("window frame: %s", server_decorated_ ? "the compositor's (xdg-decoration)" : csd_ ? "DIL's own" : "none");
    }
    const bool configured = first_configure_;
    first_configure_      = first_configure_ || again;
    if (!configured)
    {
        LOGE("the compositor never configured the window");
        return false;
    }
    return true;
}

// A toplevel with no buffer is not on the screen, but it is a window to the compositor all the same:
// GNOME's dock showed a button for it, which brought nothing forward. A window that is to stay hidden
// has none until show().
void WaylandDisplay::stay_hidden()
{
    if (!hidden_)
        return;
    if (exported_)   // (before the toplevel it names)
        zxdg_exported_v2_destroy(exported_);
    exported_ = nullptr;
    exported_handle_.clear();
    if (decor_frame_)
        decor_lib_->libdecor_frame_unref(decor_frame_);
    decor_frame_ = nullptr;
    if (deco_)   // (before its toplevel: xdg-decoration's `orphaned`)
        zxdg_toplevel_decoration_v1_destroy(deco_);
    deco_ = nullptr;
    if (toplevel_)
        xdg_toplevel_destroy(toplevel_);
    toplevel_ = nullptr;
    if (xsurface_)
        xdg_surface_destroy(xsurface_);
    xsurface_ = nullptr;
    wl::lib().wl_display_flush(display_);
}

void WaylandDisplay::show()
{
    if (hidden_)
    {
        if (!decor_frame_ && !toplevel_)
        {
            give_role();
            export_toplevel();
        }
        win_.wants_frame = win_.uncovered = true;
    }
    hidden_ = false;
}

void WaylandDisplay::export_toplevel()
{
    if (!exporter_ || exported_)
        return;
    exported_ = zxdg_exporter_v2_export_toplevel(exporter_, surface_);
    zxdg_exported_v2_add_listener(exported_, &kExported, this);
    wl::lib().wl_display_roundtrip(display_);
}

// wl_display.get_registry (opcode 1): the display is a proxy like any other.
// Written here because wl_display is not part of the generated per-interface wrappers' consumers.

//-----------------------------------------------------------------------------
// Scale and size
//-----------------------------------------------------------------------------

int WaylandDisplay::integer_scale() const { return std::max(1, (scale120_ + 119) / 120); }

// The window's logical size and the scale into its pixel size, and what the compositor is told: the
// viewport's destination with a fractional scale, else the integer buffer scale.
void WaylandDisplay::update_buffer_geometry()
{
    const int lw = std::max(1, win_.logical_w), lh = std::max(1, win_.logical_h);
    int fw, fh;
    float scale;
    if (have_fractional_)
    {
        scale = (float)scale120_ / 120.0f;
        fw    = (lw * scale120_ + 60) / 120;   // round half up, as the protocol says
        fh    = (lh * scale120_ + 60) / 120;
        wl_surface_set_buffer_scale(surface_, 1);
        wp_viewport_set_destination(viewport_, lw, lh);
    }
    else
    {
        const int s = integer_scale();
        scale       = (float)s;
        fw          = lw * s;
        fh          = lh * s;
        buffer_scale_want_ = s;   // told with the first buffer of this size (begin_present())
    }
    if (fw != win_.fb_w || fh != win_.fb_h || scale != win_.scale)
    {
        win_.fb_w    = fw;
        win_.fb_h    = fh;
        win_.scale   = scale;
        win_.resized = true;
        win_.wants_frame = true;
    }
    if (egl_window_)
        dl::WaylandEgl::get().wl_egl_window_resize(egl_window_, fw, fh, 0, 0);
    rescale_children();
    // The main window is opaque: the compositor need not blend it.
    wl_region* r = wl_compositor_create_region(compositor_);
    wl_region_add(r, 0, 0, lw, lh);
    wl_surface_set_opaque_region(surface_, r);
    wl_region_destroy(r);
}

void WaylandDisplay::apply_size(int lw, int lh)
{
    win_.logical_w = std::max(1, lw);
    win_.logical_h = std::max(1, lh);
    update_buffer_geometry();
}

void WaylandDisplay::on_preferred_scale(uint32_t scale120)
{
    if (const int f = forced_scale120())
        scale120 = (uint32_t)f;
    if (!scale120 || (int)scale120 == scale120_)
        return;
    scale120_ = (int)scale120;
    if (first_configure_)
        update_buffer_geometry();
}

void WaylandDisplay::on_output_scale(wl_output* out, int32_t scale)
{
    for (Out& o : outputs_)
        if (o.o == out)
            o.scale = std::max(1, (int)scale);
    if (have_fractional_)
        return;   // the compositor tells the fractional scale itself
    int s = 1;
    for (wl_output* e : entered_)
        for (const Out& o : outputs_)
            if (o.o == e)
                s = std::max(s, o.scale);
    if (s * 120 != scale120_ && !entered_.empty())
    {
        scale120_ = s * 120;
        if (first_configure_)
            update_buffer_geometry();
    }
}

void WaylandDisplay::on_surface_enter(wl_output* out)
{
    entered_.push_back(out);
    dil::screen::window_screen_changed();   // perhaps on another screen now
    if (have_fractional_)
        return;
    int s = 1;
    for (wl_output* e : entered_)
        for (const Out& o : outputs_)
            if (o.o == e)
                s = std::max(s, o.scale);
    if (s * 120 != scale120_)
    {
        scale120_ = s * 120;
        if (first_configure_)
            update_buffer_geometry();
    }
}

void WaylandDisplay::on_surface_leave(wl_output* out)
{
    entered_.erase(std::remove(entered_.begin(), entered_.end(), out), entered_.end());
    dil::screen::window_screen_changed();
    on_output_scale(nullptr, 0);   // recompute from the outputs still entered
}

//-----------------------------------------------------------------------------
// The screens there are
//-----------------------------------------------------------------------------
//
// One per wl_output, in the order the compositor announced them: its name
// (DP-1), make and model; its current mode over its scale; the position it
// reports. Wayland has no work area to give, so a screen's is all of it.

namespace {
WaylandDisplay* g_screens_wl = nullptr;
int wl_screen_of(const dil::WindowState* w);
} // namespace

void WaylandDisplay::on_output_geometry(wl_output* out, int32_t x, int32_t y, int32_t mm_w, const char* make,
                                        const char* model)
{
    for (Out& o : outputs_)
        if (o.o == out)
        {
            o.x     = x;
            o.y     = y;
            o.mm_w  = mm_w;
            o.make  = make ? make : "";
            o.model = model ? model : "";
        }
}

void WaylandDisplay::on_output_mode(wl_output* out, uint32_t flags, int32_t w, int32_t h, int32_t refresh_mhz)
{
    if (!(flags & WL_OUTPUT_MODE_CURRENT))
        return;
    for (Out& o : outputs_)
        if (o.o == out)
        {
            o.mode_w      = w;
            o.mode_h      = h;
            o.refresh_mhz = refresh_mhz;
        }
}

// The output the window is on (the first it entered; before it has entered any, the first
// there is): its mode's refresh. 0 where the compositor gave none -- a nested or remote one.
double WaylandDisplay::refresh_period()
{
    const Out* at = nullptr;
    for (wl_output* e : entered_)
        for (const Out& o : outputs_)
            if (!at && o.o == e)
                at = &o;
    if (!at && !outputs_.empty())
        at = &outputs_.front();
    // (Anything from 10 Hz to 1 kHz: a mode outside that is not one to pace by.)
    return at && at->refresh_mhz >= 10000 && at->refresh_mhz <= 1000000 ? 1000.0 / (double)at->refresh_mhz : 0.0;
}

void WaylandDisplay::on_output_name(wl_output* out, const char* name)
{
    for (Out& o : outputs_)
        if (o.o == out)
            o.name = name ? name : "";
}

void WaylandDisplay::push_screens()
{
    std::vector<dil::screen::Info> list;
    for (const Out& o : outputs_)
    {
        dil::screen::Info s;
        const float k  = (float)std::max(1, o.scale);
        s.name         = !o.name.empty() ? o.name : o.make + " " + o.model;
        s.manufacturer = o.make;
        s.model        = o.model;
        s.x            = (float)o.x;
        s.y            = (float)o.y;
        s.width        = (float)o.mode_w / k;
        s.height       = (float)o.mode_h / k;
        s.avail_x      = s.x;
        s.avail_y      = s.y;
        s.avail_width  = s.width;
        s.avail_height = s.height;
        s.device_pixel_ratio = k;
        if (o.mm_w > 0)
            s.pixel_density = (float)o.mode_w / (float)o.mm_w;
        list.push_back(s);
    }
    dil::screen::set_screens(list);
    if (!g_screens_wl)
    {
        g_screens_wl = this;
        dil::screen::set_window_screen_hooks(&wl_screen_of, nullptr);
    }
}

namespace {
int wl_screen_of(const dil::WindowState* w)
{
    if (!g_screens_wl)
        return 0;
    if (!w)
        return g_screens_wl->screen_index_of(&g_screens_wl->window());
    for (host::NativeWin* nw : host::native_windows())
        if (nw->kind == host::NativeWin::Kind::Window && nw->w == w)
            return g_screens_wl->screen_index_of(nw->win);
    return 0;
}
} // namespace

//-----------------------------------------------------------------------------
// Configure
//-----------------------------------------------------------------------------

void WaylandDisplay::on_toplevel_configure(int32_t w, int32_t h, wl_array* states)
{
    configure_w_ = w;
    configure_h_ = h;
    toplevel_state_ = 0;
    uint32_t* s;
    // A state this side has no bit for (a later xdg-shell's) is skipped: 1u << 32 is undefined.
    for (s = (uint32_t*)states->data; (const char*)s < (const char*)states->data + states->size; ++s)
        if (*s < 32)
            toplevel_state_ |= 1u << *s;
}

void WaylandDisplay::on_xdg_surface_configure(uint32_t serial)
{
    xdg_surface_ack_configure(xsurface_, serial);
    const bool max  = (toplevel_state_ & (1u << XDG_TOPLEVEL_STATE_MAXIMIZED)) != 0;
    const bool full = (toplevel_state_ & (1u << XDG_TOPLEVEL_STATE_FULLSCREEN)) != 0;
    win_.maximised  = max;
    win_.fullscreen = full;
    win_.active     = (toplevel_state_ & (1u << XDG_TOPLEVEL_STATE_ACTIVATED)) != 0;
    win_.suspended  = (toplevel_state_ & (1u << XDG_TOPLEVEL_STATE_SUSPENDED)) != 0;
    int w = configure_w_, h = configure_h_;
    if (w <= 0 || h <= 0)
    {
        // The client's own choice: what it had, or the spec's the first time.
        w = floating_w_ > 0 ? floating_w_ : std::max(1, spec_.width);
        h = floating_h_ > 0 ? floating_h_ : std::max(1, spec_.height);
        clamp_to_limits(w, h);
    }
    else if (!max && !full)
    {
        floating_w_ = w;
        floating_h_ = h;
    }
    first_configure_ = true;
    win_.configured  = true;
    apply_size(w, h);
    win_.wants_frame = true;
    set_lifecycle_from_state();
}

void WaylandDisplay::on_frame_configure(libdecor_configuration* cfg)
{
    int w = 0, h = 0;
    libdecor_window_state st = LIBDECOR_WINDOW_STATE_NONE;
    const bool has_size = decor_lib_->libdecor_configuration_get_content_size(cfg, decor_frame_, &w, &h);
    decor_lib_->libdecor_configuration_get_window_state(cfg, &st);
    if (!has_size || w <= 0 || h <= 0)
    {
        w = floating_w_ > 0 ? floating_w_ : std::max(1, spec_.width);
        h = floating_h_ > 0 ? floating_h_ : std::max(1, spec_.height);
        clamp_to_limits(w, h);
    }
    win_.maximised  = (st & LIBDECOR_WINDOW_STATE_MAXIMIZED) != 0;
    win_.fullscreen = (st & LIBDECOR_WINDOW_STATE_FULLSCREEN) != 0;
    win_.active     = (st & LIBDECOR_WINDOW_STATE_ACTIVE) != 0;
    if (!win_.maximised && !win_.fullscreen && has_size)
    {
        floating_w_ = w;
        floating_h_ = h;
    }
    libdecor_state* state = decor_lib_->libdecor_state_new(w, h);
    decor_lib_->libdecor_frame_commit(decor_frame_, state, cfg);
    decor_lib_->libdecor_state_free(state);
    // libdecor's frame is made of synchronized subsurfaces of ours: what it just set on them (the
    // shadow's input region, which leaves the content to us; the stacking) applies only when this
    // surface commits. Waiting for the next frame left it undone for as long as the window drew
    // nothing: the shadow, laid over the whole window, took the pointer, and DIL took that for libdecor's
    // own border and ignored it -- an app's rail and buttons were dead until the window was resized.
    first_configure_ = true;
    win_.configured  = true;
    apply_size(w, h);
    wl_surface_commit(surface_);   // after apply_size: the viewport destination must match the new size when this commits
    win_.wants_frame = true;
    set_lifecycle_from_state();
}

void WaylandDisplay::on_decoration_mode(uint32_t mode)
{
    server_decorated_ = mode == ZXDG_TOPLEVEL_DECORATION_V1_MODE_SERVER_SIDE;
    // The compositor wants the client to draw its frame: DIL's own title bar.
    csd_ = !server_decorated_;
    win_.wants_frame = true;
}

// On each change of `suspended`: into it, and out of it again -- to Active or
// Inactive by whether the window has the keyboard, as X11's _NET_WM_STATE_HIDDEN
// and Windows' restore do. Only the way in was said: a window the compositor
// stopped suspending without giving it the keyboard (a workspace switched back
// to, the focus elsewhere) read "suspended" until it was clicked (review
// 2026-11-04e).
void WaylandDisplay::set_lifecycle_from_state()
{
    if (win_.suspended == lifecycle_suspended_)
        return;
    lifecycle_suspended_ = win_.suspended;
    dil::desktop::set_lifecycle(win_.suspended ? dil::app::State::Suspended
                                               : win_.active ? dil::app::State::Active : dil::app::State::Inactive);
}

//-----------------------------------------------------------------------------
// Frames
//-----------------------------------------------------------------------------

bool WaylandDisplay::can_draw()
{
    if (!win_.configured || !esurface_)
        return false;
    if (frame_pending_)
    {
        deferred_ = true;
        return false;
    }
    return true;
}

// Input does not wait for the compositor's callback when one is pending -- but only once per callback,
// so input that comes faster than the display (a gaming mouse) is drawn at most twice a refresh.
bool WaylandDisplay::can_draw_for_input()
{
    if (!win_.configured || !esurface_)
        return false;
    return !frame_pending_ || !early_;
}

void WaylandDisplay::on_frame_done()
{
    frame_cb_      = nullptr;
    frame_pending_ = false;
    early_         = false;
    // Not wants_frame: the frame that waited for this is still due by its own reason (the host keeps
    // dirty, next, at and wants_frame while it cannot draw), and wants_frame now refuses a fast frame,
    // so setting it here made every frame of a spinner a full one.
    deferred_ = false;
}

// Ask to hear when the compositor wants the next frame, before the commit the buffer swap makes.
void WaylandDisplay::begin_present()
{
    // The buffer about to be committed was drawn at this scale (see buffer_scale_want_).
    if (buffer_scale_want_ != buffer_scale_set_ && compositor_version_ >= 3)
    {
        buffer_scale_set_ = buffer_scale_want_;
        wl_surface_set_buffer_scale(surface_, buffer_scale_set_);
    }
    // Drawn early, past a pending callback (can_draw_for_input): that callback, still to come, paces
    // the next frame; a second one would let the one after it go early too.
    if (frame_cb_)
    {
        early_ = true;
        return;
    }
    frame_cb_ = wl_surface_frame(surface_);
    wl_callback_add_listener(frame_cb_, &kFrame, this);
    frame_pending_ = true;
}

bool WaylandDisplay::swap()
{
    if (hidden_)
        return true;
    begin_present();
    return egl_.swap(esurface_);
}

int WaylandDisplay::buffer_age()
{
    return egl_.buffer_age(esurface_);
}

void WaylandDisplay::set_damage(const int* r)
{
    egl_.set_damage(esurface_, r);
}

bool WaylandDisplay::swap_damage(const int* r)
{
    if (hidden_)
        return true;
    begin_present();
    return egl_.swap_damage(esurface_, r);
}

//-----------------------------------------------------------------------------
// The loop
//-----------------------------------------------------------------------------

bool WaylandDisplay::prepare()
{
    const dl::WaylandClient& w = wl::lib();
    int dispatched = 0;
    // libdecor reads the display itself (its GTK plugin): never while we hold the read intent, or its
    // wl_display_read_events() waits for us and we wait for poll() -- a deadlock.
    if (decor_ctx_)
        dispatched += decor_lib_->libdecor_dispatch(decor_ctx_, 0) > 0 ? 1 : 0;
    while (w.wl_display_prepare_read(display_) != 0)
    {
        const int n = w.wl_display_dispatch_pending(display_);
        if (n < 0)
        {
            win_.close_requested = true;
            return false;
        }
        dispatched += n;
    }
    read_locked_ = true;
    if (dispatched > 0)
    {
        // Something just happened: let the host look before it sleeps.
        w.wl_display_cancel_read(display_);
        read_locked_ = false;
        return false;
    }
    if (w.wl_display_flush(display_) < 0 && errno != EAGAIN)
    {
        w.wl_display_cancel_read(display_);
        read_locked_ = false;
        win_.close_requested = true;
        return false;
    }
    return true;
}

// The context was lost (EGL_CONTEXT_LOST): a new one on the same display and config, which the
// surfaces there are stay good for. The swap interval is each surface's own and is said again.
bool WaylandDisplay::renew_context()
{
    if (!egl_.renew() || !egl_.make_current(esurface_))
        return false;
    egl_.set_swap_interval(0);
    renew_children();
    return true;
}

void WaylandDisplay::cancel_prepare()
{
    if (read_locked_)
    {
        wl::lib().wl_display_cancel_read(display_);
        read_locked_ = false;
    }
}

void WaylandDisplay::dispatch(bool readable)
{
    const dl::WaylandClient& w = wl::lib();
    if (read_locked_)
    {
        read_locked_ = false;
        if (readable)
        {
            if (w.wl_display_read_events(display_) < 0)
                win_.close_requested = true;
        }
        else
            w.wl_display_cancel_read(display_);
    }
    if (w.wl_display_dispatch_pending(display_) < 0)
        win_.close_requested = true;
    if (decor_ctx_)
        decor_lib_->libdecor_dispatch(decor_ctx_, 0);
    // A drag over us: the answer after the frame that heard of new keys, or took another verdict.
    if (dnd_offer_)
        dnd_answer(true);
    if (leave_pending_)
    {
        leave_pending_ = false;
        win_.active    = false;
        dil::desktop::set_lifecycle(dil::app::State::Inactive);
        // A release that would go to another program: let go of what is held.
        dil::input::cancel(now_seconds());
        win_.held = 0;
        win_.in.changes.clear();
        win_.wants_frame = true;
    }
    if (w.wl_display_get_error(display_) != 0)
    {
        LOGE("protocol error %d: the connection is gone", w.wl_display_get_error(display_));
        win_.close_requested = true;
    }
}

//-----------------------------------------------------------------------------
// Pointer
//-----------------------------------------------------------------------------

// The cursor-shape protocol's number for a CSS name.
static uint32_t cursor_shape_of(const char* name)
{
    static const struct { const char* name; uint32_t shape; } k[] = {
        { "crosshair", WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_CROSSHAIR },   { "wait", WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_WAIT },
        { "text", WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_TEXT },             { "ns-resize", WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_NS_RESIZE },
        { "ew-resize", WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_EW_RESIZE },   { "nesw-resize", WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_NESW_RESIZE },
        { "nwse-resize", WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_NWSE_RESIZE }, { "move", WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_MOVE },
        { "row-resize", WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_ROW_RESIZE }, { "col-resize", WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_COL_RESIZE },
        { "pointer", WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_POINTER },       { "not-allowed", WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_NOT_ALLOWED },
        { "help", WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_HELP },             { "progress", WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_PROGRESS },
        { "grab", WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_GRAB },             { "grabbing", WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_GRABBING },
        { "copy", WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_COPY },             { "alias", WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_ALIAS },
        { "n-resize", WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_N_RESIZE },     { "s-resize", WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_S_RESIZE },
        { "w-resize", WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_W_RESIZE },     { "e-resize", WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_E_RESIZE },
        { "nw-resize", WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_NW_RESIZE },   { "ne-resize", WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_NE_RESIZE },
        { "sw-resize", WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_SW_RESIZE },   { "se-resize", WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_SE_RESIZE },
    };
    for (const auto& e : k)
        if (!strcmp(e.name, name))
            return e.shape;
    return WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_DEFAULT;
}

void WaylandDisplay::update_cursor()
{
    // A surface not ours has its cursor set by whoever made it (libdecor's resize borders).
    if (!pointer_ || !ptr_on_surface_ || ptr_foreign_)
        return;
    const char* name = cursor_name(pw().cursor);
    if (ptr_win_ == &win_ && csd_)
    {
        switch (csd_edges(win_.in.x, win_.in.y))
        {
        case XDG_TOPLEVEL_RESIZE_EDGE_TOP: name = "n-resize"; break;
        case XDG_TOPLEVEL_RESIZE_EDGE_BOTTOM: name = "s-resize"; break;
        case XDG_TOPLEVEL_RESIZE_EDGE_LEFT: name = "w-resize"; break;
        case XDG_TOPLEVEL_RESIZE_EDGE_RIGHT: name = "e-resize"; break;
        case XDG_TOPLEVEL_RESIZE_EDGE_TOP_LEFT: name = "nw-resize"; break;
        case XDG_TOPLEVEL_RESIZE_EDGE_TOP_RIGHT: name = "ne-resize"; break;
        case XDG_TOPLEVEL_RESIZE_EDGE_BOTTOM_LEFT: name = "sw-resize"; break;
        case XDG_TOPLEVEL_RESIZE_EDGE_BOTTOM_RIGHT: name = "se-resize"; break;
        default:
            if (win_.in.y < (float)csd_px())
                name = "default";   // DIL's own title bar
            break;
        }
    }
    const std::string wanted = name ? name : "none";
    if (wanted == cursor_shown_)
        return;
    cursor_shown_ = wanted;
    apply_cursor(name);
}

void WaylandDisplay::apply_cursor(const char* name)
{
    const uint32_t serial = ptr_enter_serial_;
    if (!name)   // BlankCursor
    {
        wl_pointer_set_cursor(pointer_, serial, nullptr, 0, 0);
        return;
    }
    if (cursor_dev_)
    {
        wp_cursor_shape_device_v1_set_shape(cursor_dev_, serial, cursor_shape_of(name));
        return;
    }
    // No cursor-shape protocol: the theme's cursor on a surface of our own.
    if (!shm_ || !pointer_)
        return;
    const dl::WaylandCursor& c = dl::WaylandCursor::get();
    if (!c.ok)
        return;
    if (!cursor_theme_)
    {
        const char* sz    = getenv("XCURSOR_SIZE");
        const int   size  = sz && atoi(sz) > 0 ? atoi(sz) : cursor_theme_size_ > 0 ? cursor_theme_size_ : 24;
        const char* theme = getenv("XCURSOR_THEME");
        if (!theme && !cursor_theme_name_.empty())
            theme = cursor_theme_name_.c_str();
        cursor_theme_ = c.wl_cursor_theme_load(theme, size * integer_scale(), (struct wl_shm*)shm_);
        if (!cursor_theme_)
            return;
        cursor_surface_ = wl_compositor_create_surface(compositor_);
    }
    wl_cursor* cur = c.wl_cursor_theme_get_cursor(cursor_theme_, name);
    if (!cur)   // a theme with only the X names (DMZ-White)
    {
        static const struct { const char* css; const char* x; } k[] = {
            { "col-resize", "sb_h_double_arrow" },  { "row-resize", "sb_v_double_arrow" },
            { "ew-resize", "sb_h_double_arrow" },   { "ns-resize", "sb_v_double_arrow" },
            { "nesw-resize", "fd_double_arrow" },   { "nwse-resize", "bd_double_arrow" },
            { "n-resize", "top_side" },             { "s-resize", "bottom_side" },
            { "w-resize", "left_side" },            { "e-resize", "right_side" },
            { "nw-resize", "top_left_corner" },     { "ne-resize", "top_right_corner" },
            { "sw-resize", "bottom_left_corner" },  { "se-resize", "bottom_right_corner" },
            { "text", "xterm" },                    { "pointer", "hand2" },
            { "crosshair", "cross" },               { "wait", "watch" },
            { "progress", "left_ptr_watch" },       { "move", "fleur" },
            { "not-allowed", "crossed_circle" },    { "help", "question_arrow" },
            { "grab", "hand1" },                    { "grabbing", "fleur" },
        };
        for (const auto& e : k)
            if (!cur && !strcmp(e.css, name))
                cur = c.wl_cursor_theme_get_cursor(cursor_theme_, e.x);
    }
    if (!cur)
        cur = c.wl_cursor_theme_get_cursor(cursor_theme_, "left_ptr");
    if (!cur || cur->image_count < 1)
        return;
    wl_cursor_image* img = cur->images[0];
    wl_buffer* buf = (wl_buffer*)c.wl_cursor_image_get_buffer(img);
    const int s = integer_scale();
    wl_surface_set_buffer_scale(cursor_surface_, s);
    wl_surface_attach(cursor_surface_, buf, 0, 0);
    wl_surface_damage(cursor_surface_, 0, 0, (int)img->width / s, (int)img->height / s);
    wl_surface_commit(cursor_surface_);
    wl_pointer_set_cursor(pointer_, serial, cursor_surface_, (int)img->hotspot_x / s, (int)img->hotspot_y / s);
}

void WaylandDisplay::on_seat_caps(uint32_t caps)
{
    if ((caps & WL_SEAT_CAPABILITY_POINTER) && !pointer_)
    {
        pointer_ = wl_seat_get_pointer(seat_);
        wl_pointer_add_listener(pointer_, &kPointer, this);
        if (cursor_mgr_)
            cursor_dev_ = wp_cursor_shape_manager_v1_get_pointer(cursor_mgr_, pointer_);
    }
    else if (!(caps & WL_SEAT_CAPABILITY_POINTER) && pointer_)
    {
        wl_pointer_release(pointer_);
        pointer_ = nullptr;
    }
    if ((caps & WL_SEAT_CAPABILITY_TOUCH) && !touch_)
    {
        touch_ = wl_seat_get_touch(seat_);
        wl_touch_add_listener(touch_, &kTouch, this);
    }
    if (pointer_ && gestures_ && !pinch_)
    {
        pinch_ = zwp_pointer_gestures_v1_get_pinch_gesture(gestures_, pointer_);
        zwp_pointer_gesture_pinch_v1_add_listener(pinch_, &kPinch, this);
        swipe_ = zwp_pointer_gestures_v1_get_swipe_gesture(gestures_, pointer_);
        zwp_pointer_gesture_swipe_v1_add_listener(swipe_, &kSwipe, this);
    }
    if ((caps & WL_SEAT_CAPABILITY_KEYBOARD) && !keyboard_)
    {
        keyboard_ = wl_seat_get_keyboard(seat_);
        wl_keyboard_add_listener(keyboard_, &kKeyboard, this);
    }
    else if (!(caps & WL_SEAT_CAPABILITY_KEYBOARD) && keyboard_)
    {
        wl_keyboard_release(keyboard_);
        keyboard_ = nullptr;
    }
}

void WaylandDisplay::on_pointer_enter(uint32_t serial, wl_surface* surf, double x, double y)
{
    last_pointer_serial = serial;
    // libdecor's frame surfaces share the seat: their pointer is not the app's, and neither is their cursor.
    // (window_for_surface() answers the main window for a surface it does not know.)
    Window* const w = window_for_surface(surf);
    ptr_foreign_    = w == &win_ && surf != surface_;
    ptr_on_surface_ = !ptr_foreign_;
    if (ptr_foreign_)
        return;
    ptr_win_ = w;
    pw().pointer_inside = true;
    pw().in.x     = (float)(x * pw().scale);
    pw().in.y     = (float)(y * pw().scale);
    pw().in.valid = true;
    ptr_enter_serial_ = serial;
    cursor_shown_.clear();   // an enter leaves the cursor undefined
    update_cursor();
    pw().wants_frame = true;
}

void WaylandDisplay::on_pointer_leave()
{
    ptr_on_surface_ = false;
    if (ptr_foreign_)
    {
        ptr_foreign_ = false;
        return;
    }
    pw().pointer_inside = false;
    pw().pointer_left   = true;
    pw().wants_frame    = true;
}

void WaylandDisplay::on_pointer_motion(double x, double y)
{
    if (ptr_foreign_)
        return;
    struct AfterMotion
    {
        WaylandDisplay* d;
        ~AfterMotion()
        {
            if (d->ptr_win_ == &d->win_ && d->csd_)
                d->csd_motion();
            d->update_cursor();
        }
    } after{ this };
    pw().in.x     = (float)(x * pw().scale);
    pw().in.y     = (float)(y * pw().scale);
    pw().in.valid = true;
    pw().wants_frame = true;
}

void WaylandDisplay::on_pointer_button(uint32_t serial, uint32_t button, uint32_t state)
{
    last_pointer_serial = serial;
    input_serial_       = serial;
    if (ptr_foreign_)
        return;
    const bool down = state == WL_POINTER_BUTTON_STATE_PRESSED;
    if (ptr_win_ == &win_ && csd_pointer(serial, button, down))
        return;
    if (button == kBtnSide)
    {
        deliver_back_button(down, now_seconds(), pw().session);
        pw().wants_frame = true;
        return;
    }
    uint8_t b = 0;
    if (button == kBtnLeft)        b = dil::kLeftButton;
    else if (button == kBtnRight)  b = dil::kRightButton;
    else if (button == kBtnMiddle) b = dil::kMiddleButton;
    if (!b)
        return;
    if (pw().in.changes.size() < 256)
        pw().in.changes.push_back({ down, pw().in.x, pw().in.y, b, kbd_.modifiers() });
    pw().in.valid    = true;
    pw().wants_frame = true;
}

void WaylandDisplay::on_pointer_axis(uint32_t axis, double value, bool discrete120, int32_t v120)
{
    if (ptr_foreign_)
        return;
    // wl_pointer.axis_value120 carries wheel clicks (120 per notch) and the plain axis event the same
    // motion in surface units; when value120 is present the plain one that follows it is the same thing
    // and is ignored (the protocol says to ignore `axis_discrete` and use value120; the plain axis is
    // sent in both cases).
    float notches = 0.0f;
    if (discrete120)
    {
        notches = (float)v120 / 120.0f;
        axis_stopped_[axis ? 1 : 0] = true;   // the next plain axis event of this frame is its twin
    }
    else
    {
        if (axis_stopped_[axis ? 1 : 0])
        {
            axis_stopped_[axis ? 1 : 0] = false;
            return;
        }
        // A wheel without value120 sends 10 units a click; a touchpad's finger is in surface pixels.
        notches = axis_source_ == WL_POINTER_AXIS_SOURCE_WHEEL ? (float)(value / 10.0) : (float)(value / 40.0);
    }
    // Vertical: positive is down, which scrolls the content up; Windows' wheel is the other way.
    if (axis == WL_POINTER_AXIS_VERTICAL_SCROLL)
        pw().in.wheel_y -= notches;
    else
        pw().in.wheel_x += notches;
    pw().wants_frame = true;
}

//-----------------------------------------------------------------------------
// Keyboard
//-----------------------------------------------------------------------------

void WaylandDisplay::on_keyboard_keymap(uint32_t format, int fd, uint32_t size)
{
    if (format != WL_KEYBOARD_KEYMAP_FORMAT_XKB_V1)
    {
        close(fd);
        return;
    }
    if (!kbd_.set_keymap_fd(fd, size))
        LOGE("cannot read the compositor's keymap; keeping the default");
}

void WaylandDisplay::on_keyboard_enter(uint32_t serial, wl_surface* surf)
{
    leave_pending_ = false;
    if (Window* w = window_for_surface(surf))
        kb_win_ = w;
    // The serial the keyboard came with counts as the window's own input: what a token for bringing
    // another of the app's windows forward is made with before any key was pressed (WlChild::raise()).
    keyboard_serial_ = serial;
    kb_win_->active = true;
    win_.active = true;   // the app is active while any of its windows has the keyboard
    raise_wanted_now();
    repeat_code_ = -1;
    dil::desktop::set_lifecycle(win_.suspended ? dil::app::State::Suspended : dil::app::State::Active);
    win_.wants_frame = true;
}

void WaylandDisplay::on_keyboard_leave()
{
    // Leaving one of the app's windows for another is not the app going inactive: an enter that follows in the
    // same batch cancels this (see dispatch()).
    repeat_code_  = -1;
    leave_pending_ = true;
    kb_win_->active = false;
    kb_win_->wants_frame = true;
}

void WaylandDisplay::on_keyboard_key(uint32_t serial, uint32_t, uint32_t code, uint32_t state)
{
    keyboard_serial_ = serial;
    input_serial_    = serial;
    const bool down = state == WL_KEYBOARD_KEY_STATE_PRESSED;
    Keyboard::Result r;
    const bool sent = kbd_.press(code, down, r);
    if (down && r.repeats && !r.dead && repeat_rate_ > 0)
    {
        repeat_code_ = (int)code;
        repeat_next_ = now_seconds() + (double)repeat_delay_ / 1000.0;
    }
    else if (!down && repeat_code_ == (int)code)
        repeat_code_ = -1;
    if (sent)
        deliver_key(r, down, false, now_seconds(), kb_win_->session);
    win_.wants_frame = true;
}

void WaylandDisplay::on_keyboard_modifiers(uint32_t dep, uint32_t lat, uint32_t lock, uint32_t group)
{
    kbd_.update_mask(dep, lat, lock, group);
}

void WaylandDisplay::on_keyboard_repeat_info(int32_t rate, int32_t delay)
{
    repeat_rate_  = rate;
    repeat_delay_ = delay;
}

int WaylandDisplay::repeat_timeout_ms()
{
    if (repeat_code_ < 0 || repeat_rate_ <= 0)
        return -1;
    const double ms = (repeat_next_ - now_seconds()) * 1000.0;
    return ms <= 0.0 ? 0 : (int)(ms + 1.0);
}

void WaylandDisplay::repeat_tick()
{
    if (repeat_code_ < 0 || repeat_rate_ <= 0)
        return;
    const double now = now_seconds();
    int guard = 0;
    while (repeat_next_ <= now && guard++ < 8)
    {
        Keyboard::Result r;
        if (kbd_.press((uint32_t)repeat_code_, true, r))
            deliver_key(r, true, true, now, kb_win_->session);
        repeat_next_ += 1.0 / (double)repeat_rate_;
    }
    if (repeat_next_ <= now)
        repeat_next_ = now + 1.0 / (double)repeat_rate_;
    win_.wants_frame = true;
}

//-----------------------------------------------------------------------------
// Touch, the trackpad's gestures, the pen
//-----------------------------------------------------------------------------
//
// A touch contact is a DIL pointer of its own (pinch, MultiPointTouchArea and fling work on it); the mouse
// keeps id 0 and the contacts are id + 1. A trackpad pinch is two virtual contacts that move apart and turn
// with the gesture, so PinchHandler/PinchArea need no second code path; a three-finger swipe right is Back. The
// pen is a Stylus pointer with its pressure, hovering in proximity.

namespace {
constexpr int kPinchIdA = 1000, kPinchIdB = 1001, kPenId = 1100;
}

void WaylandDisplay::on_touch_down(int32_t id, wl_surface* surf, double x, double y)
{
    Window&     w   = *window_for_surface(surf);
    const int   did = id + 1;
    const float px  = (float)(x * w.scale), py = (float)(y * w.scale);
    if (Touch* t = touch_of(did))   // a down without its up: the old one is gone
        *t = Touch{ did, &w, px, py };
    else
        touches_.push_back(Touch{ did, &w, px, py });
    dil::input::press(did, px, py, now_seconds(), dil::PointerDevice::Touch, dil::kLeftButton, 1.0f, w.session);
    w.wants_frame = true;
}

void WaylandDisplay::on_touch_motion(int32_t id, double x, double y)
{
    Touch* t = touch_of(id + 1);
    if (!t)
        return;
    t->x = (float)(x * t->win->scale);
    t->y = (float)(y * t->win->scale);
    dil::input::move(t->did, t->x, t->y, now_seconds(), dil::PointerDevice::Touch, 1.0f, t->win->session);
    t->win->wants_frame = true;
}

void WaylandDisplay::on_touch_up(int32_t id)
{
    Touch* t = touch_of(id + 1);
    if (!t)
        return;
    // The release needs a position, and wl_touch.up has none: where it last moved to.
    const Touch was = *t;
    touches_.erase(touches_.begin() + (t - touches_.data()));
    dil::input::release(was.did, was.x, was.y, now_seconds(), dil::PointerDevice::Touch, dil::kLeftButton,
                        was.win->session);
    was.win->wants_frame = true;
}

void WaylandDisplay::on_touch_cancel()
{
    const double t = now_seconds();
    std::vector<Window*> done;
    for (const Touch& c : touches_)
        if (std::find(done.begin(), done.end(), c.win) == done.end())
        {
            done.push_back(c.win);
            dil::input::cancel(t, c.win->session);
            c.win->wants_frame = true;
        }
    if (done.empty())
        dil::input::cancel(t);
    touches_.clear();
    win_.wants_frame = true;
}

// Over the window the pointer is in -- a Window element's or a popup's too, in its own px and its own input
// queue -- as a touch keeps the window it went down on (review 2026-11-04e: every pinch went to the main
// window's, at the main window's last pointer position).
void WaylandDisplay::on_pinch_begin()
{
    Window& w  = pw();
    pinch_win_ = &w;
    pinch_on_  = true;
    pinch_cx_  = w.in.valid ? w.in.x : (float)w.fb_w * 0.5f;
    pinch_cy_  = w.in.valid ? w.in.y : (float)w.fb_h * 0.5f;
    pinch_dx_ = pinch_dy_ = 0.0f;
    pinch_angle_ = 0.0;
    const float half = 80.0f * w.scale;
    pinch_ox_ = half;
    pinch_oy_ = 0.0f;
    const double t = now_seconds();
    dil::input::press(kPinchIdA, pinch_cx_ - half, pinch_cy_, t, dil::PointerDevice::Touch, dil::kLeftButton, 1.0f,
                      w.session);
    dil::input::press(kPinchIdB, pinch_cx_ + half, pinch_cy_, t, dil::PointerDevice::Touch, dil::kLeftButton, 1.0f,
                      w.session);
    w.wants_frame = true;
}

void WaylandDisplay::on_pinch_update(double dx, double dy, double scale, double rotation)
{
    if (!pinch_on_)
        return;
    Window& w = *pinch_win_;
    pinch_dx_ += (float)(dx * w.scale);
    pinch_dy_ += (float)(dy * w.scale);
    const float half = (float)(80.0 * w.scale * (scale > 0.05 ? scale : 0.05));
    // The scale is from the gesture's start, the rotation from the previous event (pointer-gestures-v1).
    pinch_angle_ += rotation;
    const double th  = pinch_angle_ * 3.14159265358979323846 / 180.0;   // clockwise on a y-down screen
    const float  cx  = pinch_cx_ + pinch_dx_, cy = pinch_cy_ + pinch_dy_;
    const float  ox  = (float)(half * cos(th)), oy = (float)(half * sin(th));
    pinch_ox_ = ox;
    pinch_oy_ = oy;
    const double t   = now_seconds();
    dil::input::move(kPinchIdA, cx - ox, cy - oy, t, dil::PointerDevice::Touch, 1.0f, w.session);
    dil::input::move(kPinchIdB, cx + ox, cy + oy, t, dil::PointerDevice::Touch, 1.0f, w.session);
    w.wants_frame = true;
}

void WaylandDisplay::on_pinch_end(bool cancelled)
{
    if (!pinch_on_)
        return;
    pinch_on_ = false;
    Window&      w = *pinch_win_;
    const double t = now_seconds();
    const float  cx = pinch_cx_ + pinch_dx_, cy = pinch_cy_ + pinch_dy_;
    if (cancelled)
        dil::input::cancel(t, w.session);
    else
    {
        dil::input::release(kPinchIdA, cx - pinch_ox_, cy - pinch_oy_, t, dil::PointerDevice::Touch, dil::kLeftButton,
                            w.session);
        dil::input::release(kPinchIdB, cx + pinch_ox_, cy + pinch_oy_, t, dil::PointerDevice::Touch, dil::kLeftButton,
                            w.session);
    }
    w.wants_frame = true;
}

void WaylandDisplay::on_swipe_begin(uint32_t fingers)
{
    pinch_win_     = &pw();   // the window Back is for
    swipe_fingers_ = (int)fingers;
    swipe_dx_ = swipe_dy_ = 0.0;
}

void WaylandDisplay::on_swipe_update(double dx, double dy)
{
    swipe_dx_ += dx;
    swipe_dy_ += dy;
}

void WaylandDisplay::on_swipe_end(bool cancelled)
{
    // Three fingers to the right: Back, as on the phone. A little over an inch of travel.
    if (!cancelled && swipe_fingers_ == 3 && swipe_dx_ > 90.0 && fabs(swipe_dy_) < swipe_dx_ * 0.6)
    {
        const double t = now_seconds();
        deliver_back_button(true, t, pinch_win_->session);
        deliver_back_button(false, t, pinch_win_->session);
        pinch_win_->wants_frame = true;
    }
    swipe_fingers_ = 0;
}

void WaylandDisplay::on_tool_added(zwp_tablet_tool_v2* tool)
{
    zwp_tablet_tool_v2_add_listener(tool, &kTool, this);
}

void WaylandDisplay::on_tool_proximity(bool in, wl_surface* surf)
{
    pen_in_ = in;
    if (in)
        pen_win_ = window_for_surface(surf);   // the pen's motion is in that surface's coordinates
    if (!in)
    {
        if (pen_down_)
        {
            dil::input::release(kPenId, pen_x_, pen_y_, now_seconds(), dil::PointerDevice::Stylus, dil::kLeftButton,
                                pen_win_->session);
            pen_down_ = false;
        }
        dil::input::leave(now_seconds(), pen_win_->session);
    }
    pen_win_->wants_frame = true;
}

void WaylandDisplay::on_tool_down(bool down) { pen_pressed_ = down; }
void WaylandDisplay::on_tool_motion(double x, double y)
{
    pen_x_ = (float)(x * pen_win_->scale);
    pen_y_ = (float)(y * pen_win_->scale);
}
void WaylandDisplay::on_tool_pressure(uint32_t p) { pen_pressure_ = (float)p / 65535.0f; }

// The tablet protocol batches a pen's state into a frame: down / up and the position are acted on then.
void WaylandDisplay::on_tool_frame()
{
    const double t = now_seconds();
    if (!pen_in_)
        return;
    dil::input::Session* const s = pen_win_->session;
    if (pen_pressed_ && !pen_down_)
    {
        pen_down_ = true;
        dil::input::press(kPenId, pen_x_, pen_y_, t, dil::PointerDevice::Stylus, dil::kLeftButton,
                          pen_pressure_ > 0.0f ? pen_pressure_ : 1.0f, s);
    }
    else if (pen_down_ && !pen_pressed_)
    {
        pen_down_ = false;
        dil::input::release(kPenId, pen_x_, pen_y_, t, dil::PointerDevice::Stylus, dil::kLeftButton, s);
    }
    else if (pen_down_)
        dil::input::move(kPenId, pen_x_, pen_y_, t, dil::PointerDevice::Stylus, pen_pressure_, s);
    else
        dil::input::hover(pen_x_, pen_y_, t, dil::PointerDevice::Stylus, s);
    pen_win_->wants_frame = true;
}

//-----------------------------------------------------------------------------
// The input method (text-input-v3)
//-----------------------------------------------------------------------------
//
// An editor with active focus takes composition: its pre-edit text is shown inline (TextInput::set_preedit), the
// committed result is typed into it (TextInput::commit), and the compositor puts the candidate window at the
// caret (set_cursor_rectangle). With no editor focused the text input is disabled, so a screen that takes no
// typing never sees one. State is double-buffered on both sides: the compositor's events accumulate until `done`;
// ours go out at commit().

namespace {

WaylandDisplay* g_ime_display = nullptr;

// Input-method hints -> a content purpose.
uint32_t purpose_of(const TextInput& e)
{
    if (e.echo_mode == TextInput::EchoMode::Password || e.echo_mode == TextInput::EchoMode::PasswordEchoOnEdit)
        return ZWP_TEXT_INPUT_V3_CONTENT_PURPOSE_PASSWORD;
    if (e.input_method_hints & 0x10000)    // ImhDigitsOnly
        return ZWP_TEXT_INPUT_V3_CONTENT_PURPOSE_DIGITS;
    if (e.input_method_hints & 0x20000)    // ImhFormattedNumbersOnly
        return ZWP_TEXT_INPUT_V3_CONTENT_PURPOSE_NUMBER;
    if (e.input_method_hints & 0x200000)   // ImhEmailCharactersOnly
        return ZWP_TEXT_INPUT_V3_CONTENT_PURPOSE_EMAIL;
    if (e.input_method_hints & 0x400000)   // ImhUrlCharactersOnly
        return ZWP_TEXT_INPUT_V3_CONTENT_PURPOSE_URL;
    return ZWP_TEXT_INPUT_V3_CONTENT_PURPOSE_NORMAL;
}

// A byte offset of the UTF-8 text at a code-point index.
size_t byte_offset(const std::string& s, int cp)
{
    size_t i = 0;
    while (cp > 0 && i < s.size())
    {
        ++i;
        while (i < s.size() && ((unsigned char)s[i] & 0xC0) == 0x80)
            ++i;
        --cp;
    }
    return i;
}

} // namespace

void install_ime_hooks(WaylandDisplay* d)
{
    g_ime_display = d;
    dil::desktop::ImeHooks h;
    h.show = [](TextInput& e) { if (g_ime_display) g_ime_display->ime_show(e); };
    h.hide = [](TextInput& e) { if (g_ime_display) g_ime_display->ime_hide(e); };
    h.poll = [](TextInput& e) { if (g_ime_display) g_ime_display->ime_poll(e); };
    dil::desktop::set_ime_hooks(h);
}

// Tells the compositor about the focused editor: its text around the cursor, the caret, the kind of content.
// `force`: everything again (just enabled); otherwise only what moved.
void WaylandDisplay::ti_sync(bool force)
{
    if (!ti_ || !ti_focused_ || !ime_target_)
        return;
    TextInput& e = *ime_target_;
    const std::string text = e.text();
    // Code-point cursor and anchor -> UTF-8 byte offsets, which is what the protocol counts in.
    const int cur_cp = e.cursor_position();
    const int sel_a  = e.selection_start() == e.selection_end() ? cur_cp
                      : (e.selection_start() == cur_cp ? e.selection_end() : e.selection_start());
    const int cur    = (int)byte_offset(text, cur_cp);
    const int anc    = (int)byte_offset(text, sel_a);
    const dil::Rect r = e.ime_caret_rect();
    const float inv   = win_.scale > 0.0f ? 1.0f / win_.scale : 1.0f;
    const int rx = (int)(r.x * inv), ry = (int)(r.y * inv), rh = std::max(1, (int)(r.h * inv + 0.5f));
    bool changed = force;
    if (force)
    {
        zwp_text_input_v3_enable(ti_);
        zwp_text_input_v3_set_content_type(ti_, ZWP_TEXT_INPUT_V3_CONTENT_HINT_NONE, purpose_of(e));
        ti_enabled_ = true;
    }
    if (force || text != ti_sent_text_ || cur != ti_sent_cursor_ || anc != ti_sent_anchor_)
    {
        // The protocol caps the surrounding text; send a window around the caret if it is long.
        constexpr size_t kMax = 3500;
        std::string around = text;
        int c = cur, a = anc;
        if (around.size() > kMax)
        {
            size_t from = cur > (int)kMax / 2 ? (size_t)cur - kMax / 2 : 0;
            while (from < around.size() && ((unsigned char)around[from] & 0xC0) == 0x80)
                ++from;
            size_t to = std::min(around.size(), from + kMax);
            while (to > from && to < around.size() && ((unsigned char)around[to] & 0xC0) == 0x80)
                --to;
            around = around.substr(from, to - from);
            c -= (int)from;
            a -= (int)from;
            // A selection reaching past the window keeps its anchor at the window's edge: an offset outside the
            // text sent is no place in it (review 2026-11-04e).
            const int len = (int)around.size();
            c = std::max(0, std::min(c, len));
            a = std::max(0, std::min(a, len));
        }
        zwp_text_input_v3_set_surrounding_text(ti_, around.c_str(), c, a);
        zwp_text_input_v3_set_text_change_cause(ti_, ZWP_TEXT_INPUT_V3_CHANGE_CAUSE_OTHER);
        ti_sent_text_   = text;
        ti_sent_cursor_ = cur;
        ti_sent_anchor_ = anc;
        changed = true;
    }
    if (force || rx != ti_sent_x_ || ry != ti_sent_y_ || rh != ti_sent_h_)
    {
        zwp_text_input_v3_set_cursor_rectangle(ti_, rx, ry, 1, rh);
        ti_sent_x_ = rx;
        ti_sent_y_ = ry;
        ti_sent_h_ = rh;
        changed = true;
    }
    if (changed)
    {
        zwp_text_input_v3_commit(ti_);
        ++ti_serial_;
        wl::lib().wl_display_flush(display_);
    }
}

void WaylandDisplay::ime_show(TextInput& e)
{
    ime_target_ = &e;
    ti_sent_cursor_ = -1;
    ti_sync(true);
}

void WaylandDisplay::ime_hide(TextInput& e)
{
    if (ime_target_ != &e)
        return;
    ime_target_ = nullptr;
    // Composition ends with the focus: what was being composed is dropped.
    e.set_preedit(std::u32string());
    if (ti_ && ti_focused_ && ti_enabled_)
    {
        zwp_text_input_v3_disable(ti_);
        zwp_text_input_v3_commit(ti_);
        ++ti_serial_;
        wl::lib().wl_display_flush(display_);
    }
    ti_enabled_ = false;
}

void WaylandDisplay::ime_poll(TextInput& e)
{
    if (ime_target_ == &e)
        ti_sync(false);
}

void WaylandDisplay::on_ti_done(uint32_t)
{
    TextInput* e = ime_target_;
    const bool del = ti_del_before_ || ti_del_after_;
    if (e)
    {
        // 1. the old pre-edit goes; 2. the surrounding text the input method deleted; 3. its commit string is
        // typed; 4. the new pre-edit is shown.
        e->set_preedit(std::u32string());
        if (del)
        {
            const std::string text = e->text();
            const size_t cur_b = byte_offset(text, e->cursor_position());
            const size_t from_b = cur_b > ti_del_before_ ? cur_b - ti_del_before_ : 0;
            const size_t to_b   = std::min(text.size(), cur_b + (size_t)ti_del_after_);
            const int    from   = (int)utf32_of(text.substr(0, from_b)).size();
            const int    to     = (int)utf32_of(text.substr(0, to_b)).size();
            e->remove(from, to);
        }
        if (ti_commit_set_ && !ti_commit_.empty())
            e->commit(utf32_of(ti_commit_));
        if (ti_preedit_set_ && !ti_preedit_.empty())
            e->set_preedit(utf32_of(ti_preedit_));
    }
    ti_del_before_ = ti_del_after_ = 0;
    ti_commit_.clear();
    ti_preedit_.clear();
    ti_commit_set_ = ti_preedit_set_ = false;
    win_.wants_frame = true;
    // Our state moved (the text changed): tell it, so the next commit sees the surrounding text it expects.
    ti_sync(false);
}

//-----------------------------------------------------------------------------
// Clipboard
//-----------------------------------------------------------------------------

namespace {

// What the clipboard's text is offered and asked for as, best first.
const char* const kTextMimes[] = { "text/plain;charset=utf-8", "text/plain", "UTF8_STRING", "TEXT", "STRING" };

} // namespace

void WaylandDisplay::on_data_offer(wl_data_offer* offer)
{
    offers_.push_back({ offer, {} });
    wl_data_offer_add_listener(offer, &kDataOffer, this);
}

void WaylandDisplay::on_offer_mime(wl_data_offer* offer, const char* mime)
{
    for (OfferInfo& o : offers_)
        if (o.offer == offer)
            o.mimes.push_back(mime);
}

void WaylandDisplay::on_selection(wl_data_offer* offer)
{
    // The new selection is one of the announced offers (or none: the clipboard was cleared); the old and the
    // unused ones are let go.
    wl_data_offer* keep = offer;
    for (const OfferInfo& o : offers_)
        if (o.offer != keep && o.offer != dnd_offer_)
            wl_data_offer_destroy(o.offer);
    std::vector<OfferInfo> kept;
    for (const OfferInfo& o : offers_)
        if (o.offer == keep || (dnd_offer_ && o.offer == dnd_offer_))
            kept.push_back(o);
    offers_.swap(kept);
    if (selection_ && selection_ != keep)
    {
        // (destroyed above if it was still in the list)
    }
    selection_ = keep;
    // Our own, cancelled by the compositor, is handled by on_source_cancelled(); a selection that is
    // somebody else's means we no longer own it.
}

void WaylandDisplay::on_source_send(const char* mime, int fd)
{
    // Short text goes straight into the pipe; a long one, which could block this thread on a slow reader, goes
    // from a thread of its own. Beyond text, the item of that type.
    std::string text = source_text_;
    for (const auto& it : source_items_)
        if (mime && it.first == mime)
            text = it.second;
    if (text.size() < 32 * 1024)
    {
        const char* p = text.data();
        size_t left   = text.size();
        while (left)
        {
            const ssize_t n = write(fd, p, left);
            if (n <= 0)
            {
                if (n < 0 && errno == EINTR)
                    continue;
                break;
            }
            p += n;
            left -= (size_t)n;
        }
        close(fd);
        return;
    }
    std::thread([text, fd] {
        const char* p = text.data();
        size_t left   = text.size();
        while (left)
        {
            const ssize_t n = write(fd, p, left);
            if (n <= 0)
            {
                if (n < 0 && errno == EINTR)
                    continue;
                break;
            }
            p += n;
            left -= (size_t)n;
        }
        close(fd);
    }).detach();
}

void WaylandDisplay::on_source_cancelled(wl_data_source* src)
{
    if (src == source_)
    {
        wl_data_source_destroy(source_);
        source_ = nullptr;
        source_text_.clear();
    }
}

void WaylandDisplay::set_clipboard_text(const std::string& text)
{
    if (!data_mgr_ || !data_dev_)
        return;
    source_items_.clear();
    if (source_)
    {
        wl_data_source_destroy(source_);
        source_ = nullptr;
    }
    source_text_ = text;
    source_ = wl_data_device_manager_create_data_source(data_mgr_);
    wl_data_source_add_listener(source_, &kDataSource, this);
    for (const char* m : kTextMimes)
        wl_data_source_offer(source_, m);
    wl_data_device_set_selection(data_dev_, source_, input_serial_);
    wl::lib().wl_display_flush(display_);
}

std::vector<std::string> WaylandDisplay::clipboard_types()
{
    std::vector<std::string> out;
    if (source_)
    {
        if (source_items_.empty())
            out.push_back("text/plain;charset=utf-8");
        for (const auto& it : source_items_)
            out.push_back(it.first);
        return out;
    }
    for (const OfferInfo& o : offers_)
        if (o.offer == selection_)
            out = o.mimes;
    return out;
}

bool WaylandDisplay::clipboard_read(const std::string& mime, std::string& out)
{
    if (source_)
    {
        for (const auto& it : source_items_)
            if (it.first == mime)
            {
                out = it.second;
                return true;
            }
        return false;
    }
    if (!selection_)
        return false;
    out = read_offer(selection_, mime.c_str());
    return !out.empty();
}

void WaylandDisplay::clipboard_put(const std::vector<std::pair<std::string, std::string>>& items)
{
    if (!data_mgr_ || !data_dev_ || items.empty())
        return;
    if (source_)
    {
        wl_data_source_destroy(source_);
        source_ = nullptr;
    }
    source_items_ = items;
    source_text_.clear();
    source_ = wl_data_device_manager_create_data_source(data_mgr_);
    wl_data_source_add_listener(source_, &kDataSource, this);
    for (const auto& it : source_items_)
        wl_data_source_offer(source_, it.first.c_str());
    wl_data_device_set_selection(data_dev_, source_, input_serial_);
    wl::lib().wl_display_flush(display_);
}

std::string WaylandDisplay::clipboard_text()
{
    // We own it: no round trip through the compositor. What clipboard_put()
    // offered (HTML with its plain text, copied files) holds its text among
    // the items, source_text_ being only set_clipboard_text()'s: pasted back
    // into the app, it came out empty (review 2026-11-04b).
    if (source_)
    {
        for (const char* want : kTextMimes)
            for (const auto& it : source_items_)
                if (it.first == want)
                    return it.second;
        return source_text_;
    }
    if (!selection_)
        return std::string();
    const std::vector<std::string>* mimes = nullptr;
    for (const OfferInfo& o : offers_)
        if (o.offer == selection_)
            mimes = &o.mimes;
    if (!mimes)
        return std::string();
    const char* pick = nullptr;
    for (const char* want : kTextMimes)
    {
        for (const std::string& m : *mimes)
            if (m == want)
            {
                pick = want;
                break;
            }
        if (pick)
            break;
    }
    if (!pick)
        return std::string();
    return read_offer(selection_, pick);
}

// What an offer holds as `mime`, through a pipe its owner writes into; not
// waited on for ever (a client that never answers).
std::string WaylandDisplay::read_offer(wl_data_offer* offer, const char* mime)
{
    int fds[2];
    if (pipe2(fds, O_CLOEXEC) != 0)
        return std::string();
    wl_data_offer_receive(offer, mime, fds[1]);
    wl::lib().wl_display_flush(display_);
    close(fds[1]);
    // The owner writes straight into the pipe; wait for it, but not for ever (a client that never answers).
    std::string out;
    char        buf[4096];
    const double until = now_seconds() + 1.5;
    for (;;)
    {
        const double left = until - now_seconds();
        if (left <= 0.0)
            break;
        struct pollfd p = { fds[0], POLLIN, 0 };
        const int r = poll(&p, 1, (int)(left * 1000.0) + 1);
        if (r <= 0)
            break;
        const ssize_t n = read(fds[0], buf, sizeof buf);
        if (n <= 0)
            break;
        out.append(buf, (size_t)n);
        if (out.size() > (64u << 20))
            break;
    }
    close(fds[0]);
    return out;
}


//-----------------------------------------------------------------------------
// Drags from other apps
//-----------------------------------------------------------------------------
//
// Over the main window, or a Window element's, each in its own
// px. File managers offer text/uri-list (file:// URIs, one a line); editors and
// browsers text. What the drag carries is read at the drop -- unless it is our
// own, back over us, which is never read.

const dil::WindowState* WaylandDisplay::state_for(Window* w)
{
    if (!w || w == &win_)
        return nullptr;
    for (host::NativeWin* nw : host::native_windows())
        if (nw->win == w && nw->kind == host::NativeWin::Kind::Window)
            return nw->w;
    return nullptr;
}

// A text/uri-list as files (file: URIs as paths) and, with none, its first line as text (a link dragged
// from a browser).
static void uri_list(const std::string& body, std::vector<std::string>& files, std::string& text)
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
        std::string path;
        if (line.compare(0, 7, "file://") == 0)
        {
            path += dil::percent_decoded(line, 7);   // checked escapes (review 2026-11-08)
            const size_t slash = path.find('/');   // file://host/path: the host goes
            files.push_back(slash == std::string::npos ? path : path.substr(slash));
        }
        else if (text.empty())
            text = line;
    }
}

// The answer to the drag over us: whether a DropArea would take it, and with which action.
//
// The keys. A window a drag passes over has not the keyboard, and no key reaches it: the one word of Ctrl
// and Shift is the action the compositor picks (wl_data_offer.action) -- the one the keys force when both
// sides allow it (Ctrl: copy; Shift: move), else the one we prefer. So we allow copy and move and prefer
// what the app would do (the DropArea's verdict): an action other than that one is a key held. And while
// one is thought held we prefer the *other* action, so that the day it is let go the compositor's choice
// changes and says so. The keys so found go to the runtime as any drop target's
// (dil::external_drag_actions()), and the DropArea proposes by them.
//
// An app that does not follow the key (its verdict stays another action) is not left allowing both: the
// other app would be told an action that is not the one done -- a move, for what was copied. It allows its
// own alone then, and the keys are not looked for until its verdict agrees again.
void WaylandDisplay::dnd_answer(bool from_loop)
{
    if (!dnd_offer_)
        return;
    if (dnd_wait_ && !from_loop)
        return;   // the frame has the new keys to hear first: the verdict is the old ones'
    dnd_wait_ = false;
    const bool v3 = wl_data_offer_get_version(dnd_offer_) >= 3;
    uint32_t   theirs = WL_DATA_DEVICE_MANAGER_DND_ACTION_COPY;
    if (v3)
    {
        theirs = 0;
        for (const OfferInfo& o : offers_)
            if (o.offer == dnd_offer_)
                theirs = o.actions;
        if (!theirs)   // not said yet
            theirs = WL_DATA_DEVICE_MANAGER_DND_ACTION_COPY | WL_DATA_DEVICE_MANAGER_DND_ACTION_MOVE;
    }
    int supported = ((theirs & WL_DATA_DEVICE_MANAGER_DND_ACTION_COPY) ? (int)dil::CopyAction : 0) |
                    ((theirs & WL_DATA_DEVICE_MANAGER_DND_ACTION_MOVE) ? (int)dil::MoveAction : 0);
    if (!supported)
        supported = dil::CopyAction;   // "ask" alone: a copy is what we can do
    dnd_supported_ = supported;
    dil::external_drag_actions(supported, dnd_mods_);
    const bool take = dnd_mime_ && dil::external_drag_over(dnd_at_, state_for(dnd_win_));
    wl_data_offer_accept(dnd_offer_, dnd_serial_, take ? dnd_mime_ : nullptr);
    if (!v3)
        return;
    const uint32_t copy = WL_DATA_DEVICE_MANAGER_DND_ACTION_COPY, move = WL_DATA_DEVICE_MANAGER_DND_ACTION_MOVE;
    uint32_t       mine = 0, pref = 0;
    if (take)
    {
        const uint32_t does   = dil::external_drag_action() == dil::MoveAction ? move : copy;
        const uint32_t forced = (dnd_mods_ & dil::keys::ShiftModifier) ? move
                              : (dnd_mods_ & dil::keys::ControlModifier) ? copy : 0;
        if (!forced)
        {
            mine = copy | move;
            pref = does;
        }
        else if (does == forced)
        {
            mine = copy | move;
            pref = forced == copy ? move : copy;
        }
        else
            mine = pref = does;
    }
    if (mine != dnd_mine_ || pref != dnd_pref_)
    {
        wl_data_offer_set_actions(dnd_offer_, mine, pref);
        dnd_mine_ = mine;
        dnd_pref_ = pref;
        // Its choice by this may be the one it had (a key forcing it): no word comes then. So the keys
        // are read once it has heard us, not at its next word alone.
        if (dnd_sync_)
            wl_callback_destroy(dnd_sync_);
        dnd_sync_ = wl_display_sync(display_);
        wl_callback_add_listener(dnd_sync_, &kDndSync, this);
    }
}

void WaylandDisplay::on_offer_actions(wl_data_offer* offer, uint32_t actions)
{
    for (OfferInfo& o : offers_)
        if (o.offer == offer)
            o.actions = actions;
}

// The compositor's choice: see dnd_answer(). It says something of the keys only while we allow both, and
// only once it is its choice by what we last said (a choice made by an older preference would read as a
// key).
void WaylandDisplay::on_offer_action(wl_data_offer* offer, uint32_t action)
{
    if (offer != dnd_offer_)
        return;
    dnd_action_ = action;
    if (!dnd_sync_)
        dnd_read_keys();
}

void WaylandDisplay::on_dnd_synced(wl_callback* cb)
{
    wl_callback_destroy(cb);
    if (cb != dnd_sync_)
        return;
    dnd_sync_ = nullptr;
    dnd_read_keys();
}

void WaylandDisplay::dnd_read_keys()
{
    const uint32_t copy = WL_DATA_DEVICE_MANAGER_DND_ACTION_COPY, move = WL_DATA_DEVICE_MANAGER_DND_ACTION_MOVE;
    if (!dnd_offer_ || dnd_mine_ != (copy | move) || (dnd_action_ != copy && dnd_action_ != move))
        return;
    const int mods = dnd_action_ == dnd_pref_ ? 0
                   : dnd_action_ == copy ? (int)dil::keys::ControlModifier : (int)dil::keys::ShiftModifier;
    if (mods == dnd_mods_)
        return;
    dnd_mods_ = mods;
    dnd_wait_ = true;
    // The DropArea hears the new proposal at its next tick; the answer follows it (prepare()).
    dil::external_drag_actions(dnd_supported_, dnd_mods_);
    if (dnd_win_)
        dnd_win_->wants_frame = true;
}

void WaylandDisplay::on_dnd_enter(uint32_t serial, wl_surface* surf, double x, double y, wl_data_offer* offer)
{
    if (!offer)
        return;
    dnd_win_    = window_for_surface(surf);
    dnd_offer_  = offer;
    dnd_serial_ = serial;
    dnd_mime_   = nullptr;
    dnd_mods_   = 0;
    dnd_mine_ = dnd_pref_ = ~0u;
    dnd_wait_   = false;
    dnd_action_ = 0;
    if (dnd_sync_)
    {
        wl_callback_destroy(dnd_sync_);
        dnd_sync_ = nullptr;
    }
    bool ours   = false;
    for (const OfferInfo& o : offers_)
        if (o.offer == offer && drag_src_)
        {
            // Ours, back over one of our windows: any type it offers will do.
            ours = true;
            if (!o.mimes.empty())
            {
                dnd_own_mime_ = o.mimes.front();
                dnd_mime_     = dnd_own_mime_.c_str();
            }
        }
        else if (o.offer == offer)
        {
            for (const std::string& m : o.mimes)
                if (m == "text/uri-list")
                    dnd_mime_ = "text/uri-list";
            for (const char* want : kTextMimes)
                if (!dnd_mime_)
                    for (const std::string& m : o.mimes)
                        if (m == want)
                        {
                            dnd_mime_ = want;
                            break;
                        }
        }
    dnd_at_ = dil::Vec2((float)(x * dnd_win_->scale), (float)(y * dnd_win_->scale));
    if (dnd_mime_)
    {
        // Another app's files are read now, not at the drop alone: the app can say what a drop of *these*
        // would do while they are still over it (dil::external_drag_files()). Ours the runtime knows.
        std::vector<std::string> files;
        if (!ours && !strcmp(dnd_mime_, "text/uri-list"))
        {
            std::string text;
            uri_list(read_offer(dnd_offer_, dnd_mime_), files, text);
        }
        dil::external_drag_carries(files);
        dil::external_drag_enter(dnd_at_, state_for(dnd_win_));
    }
    dnd_answer();
    dnd_win_->wants_frame = true;
}

void WaylandDisplay::on_dnd_motion(double x, double y)
{
    if (!dnd_offer_)
        return;
    dnd_at_ = dil::Vec2((float)(x * dnd_win_->scale), (float)(y * dnd_win_->scale));
    if (dnd_mime_)
        dil::external_drag_move(dnd_at_, state_for(dnd_win_));
    dnd_answer();
    dnd_win_->wants_frame = true;
}

void WaylandDisplay::on_dnd_leave()
{
    if (!dnd_offer_)
        return;
    if (dnd_mime_)
        dil::external_drag_leave();
    for (size_t i = 0; i < offers_.size(); ++i)
        if (offers_[i].offer == dnd_offer_ && dnd_offer_ != selection_)
        {
            wl_data_offer_destroy(dnd_offer_);
            offers_.erase(offers_.begin() + (long)i);
            break;
        }
    dnd_offer_ = nullptr;
    dnd_mime_  = nullptr;
    win_.wants_frame = true;
}

void WaylandDisplay::on_dnd_drop()
{
    if (!dnd_offer_ || !dnd_mime_)
    {
        on_dnd_leave();
        return;
    }
    // Ours: what it carries is known without reading the pipe we would fill -- and is still said.
    // The runtime knows it for a drag an element began (Drag.active) and takes none of this then;
    // one a program handed the host itself (dil::drag_out_host(), as a file manager does for its
    // rows) is no drag of the runtime's, and landed with nothing in it: no DropArea heard of it.
    std::string body;
    const char* mime = dnd_mime_;
    if (drag_src_)
    {
        mime = "";
        for (const auto& it : drag_items_)
            if (it.first == "text/uri-list")
            {
                body = it.second;
                mime = "text/uri-list";
            }
        if (!*mime)
            for (const auto& it : drag_items_)
                if (it.first == "text/plain;charset=utf-8")
                    body = it.second;
    }
    else
        body = read_offer(dnd_offer_, dnd_mime_);
    std::vector<std::string> files;
    std::string              text;
    if (!strcmp(mime, "text/uri-list"))
        uri_list(body, files, text);
    else
        text = body;
    const bool took = dil::external_drag_drop(dnd_at_, files, text, state_for(dnd_win_));
    if (wl_data_offer_get_version(dnd_offer_) >= 3 && took)
        wl_data_offer_finish(dnd_offer_);
    dnd_mime_ = nullptr;   // the drop said what happened: leave() only lets the offer go
    on_dnd_leave();
}

//-----------------------------------------------------------------------------
// Drags out: an Automatic drag of ours
//-----------------------------------------------------------------------------
//
// A data source offering Drag.mimeData's types (text/plain as the text types
// the clipboard offers too) and text/uri-list for Drag.urls, started from the
// press the pointer is in -- the compositor takes the pointer from there, so
// what DIL held ends as a cancel. No icon surface: the cursor says it.

bool WaylandDisplay::drag_out_start(const dil::DragOut& out)
{
    if (!data_mgr_ || !data_dev_ || drag_src_ || !last_pointer_serial || !pw().held)
        return false;   // no seat, one already out, or let go already: it stays in the app
    wl_surface* const origin = surface_for(ptr_win_);
    if (!origin)
        return false;
    drag_items_.clear();
    for (const auto& kv : out.data)
    {
        if (kv.first == "text/plain")
        {
            drag_items_.push_back({ "text/plain;charset=utf-8", kv.second });
            drag_items_.push_back({ "text/plain", kv.second });
            drag_items_.push_back({ "UTF8_STRING", kv.second });
        }
        else
            drag_items_.push_back(kv);
    }
    if (!out.urls.empty())
    {
        std::string list;
        for (const std::string& u : out.urls)
            list += u + "\r\n";   // RFC 2483's line ends
        drag_items_.push_back({ "text/uri-list", list });
    }
    if (drag_items_.empty())
        return false;
    drag_src_ = wl_data_device_manager_create_data_source(data_mgr_);
    wl_data_source_add_listener(drag_src_, &kDragSource, this);
    for (const auto& it : drag_items_)
        wl_data_source_offer(drag_src_, it.first.c_str());
    // What it allows: a copy, and a move where the app allows one (there is no link here). The compositor
    // says which it is to be (on_drag_action()), by the keys held and by what the other side prefers.
    if (wl_data_source_get_version(drag_src_) >= 3)
        wl_data_source_set_actions(drag_src_,
                                   WL_DATA_DEVICE_MANAGER_DND_ACTION_COPY |
                                       ((out.supported & dil::MoveAction) ? WL_DATA_DEVICE_MANAGER_DND_ACTION_MOVE : 0));
    drag_action_       = 0;
    drag_ended_        = out.ended;
    drag_ended_action_ = out.ended_action;
    wl_data_device_start_drag(data_dev_, drag_src_, origin, nullptr, last_pointer_serial);
    pw().in.cancel   = true;
    pw().wants_frame = true;
    wl::lib().wl_display_flush(display_);
    return true;
}

void WaylandDisplay::on_drag_send(const char* mime, int fd)
{
    std::string bytes;
    for (const auto& it : drag_items_)
        if (mime && it.first == mime)
            bytes = it.second;
    // From a thread of its own: the reader may be slow, or -- dropped on
    // ourselves by another path -- this very thread.
    std::thread([bytes, fd] {
        const char* p = bytes.data();
        size_t left   = bytes.size();
        while (left)
        {
            const ssize_t n = write(fd, p, left);
            if (n <= 0)
            {
                if (n < 0 && errno == EINTR)
                    continue;
                break;
            }
            p += n;
            left -= (size_t)n;
        }
        close(fd);
    }).detach();
}

void WaylandDisplay::on_drag_end(bool dropped, bool done)
{
    // The first word is the one the runtime hears: dropped over someone who
    // took it, or cancelled before that.
    void (*const ended)(bool)       = drag_ended_;
    void (*const ended_action)(int) = drag_ended_action_;
    drag_ended_        = nullptr;
    drag_ended_action_ = nullptr;
    if (ended_action)
        ended_action(!dropped ? (int)dil::IgnoreAction
                     : drag_action_ == WL_DATA_DEVICE_MANAGER_DND_ACTION_MOVE ? (int)dil::MoveAction
                                                                               : (int)dil::CopyAction);
    else if (ended)
        ended(dropped);
    if (done && drag_src_)
    {
        wl_data_source_destroy(drag_src_);
        drag_src_ = nullptr;
        drag_items_.clear();
    }
    win_.wants_frame = true;
}

//-----------------------------------------------------------------------------
// Windows of Window elements: second toplevels, parented to the main one
//-----------------------------------------------------------------------------
//
// A Wayland client cannot place a window or raise another: the compositor does (the Window's x and y are read
// back as 0 and `raise()` is a request it may ignore). Each has a surface, EGL window and frame callback of its
// own and the same scale as the main window; the frame comes from the compositor (xdg-decoration or libdecor).

class WlChild final : public Child
{
public:
    WlChild(WaylandDisplay* d, const ChildSpec& spec) : d_(d), spec_(spec) {}
    ~WlChild() override;
    bool create();

    Window& window() override { return win_; }
    bool    make_current() override
    {
        if (!d_->egl_.make_current(esurface_))
            return false;
        // Paced by frame callbacks, as the main window: the interval is each surface's own, and left
        // at EGL's 1 the swap itself waits for the compositor's last frame callback -- for good, when
        // the surface was unmapped meanwhile (drop_popup_role()) and that callback never comes.
        if (!interval_set_)
        {
            interval_set_ = true;
            d_->egl_.set_swap_interval(0);
        }
        return true;
    }
    bool    swap() override
    {
        // The buffer about to be committed was drawn at this scale (WaylandDisplay::buffer_scale_want_).
        if (buffer_scale_want_ != buffer_scale_set_)
        {
            buffer_scale_set_ = buffer_scale_want_;
            wl_surface_set_buffer_scale(surface_, buffer_scale_set_);
        }
        frame_cb_ = wl_surface_frame(surface_);
        wl_callback_add_listener(frame_cb_, &kChildFrame, this);
        frame_pending_ = true;
        return d_->egl_.swap(esurface_);
    }
    bool can_draw() override
    {
        if (!win_.configured || !esurface_)
            return false;
        if (frame_pending_)
        {
            deferred_ = true;
            return false;
        }
        return true;
    }
    void set_title(const std::string& t) override;
    void resize(int w, int h) override { apply_size(w, h); }
    void show() override {}
    void set_fullscreen(bool on) override;
    void set_maximised(bool on) override;
    void minimise() override;
    // Raised and given the keyboard through xdg-activation, with a token for the last input the app had --
    // what a compositor asks before it lets a window come forward. Nothing where there is no xdg-activation.
    void raise() override;
    void set_size_limits(int min_w, int min_h, int max_w, int max_h) override;

    // A popup's (create_popup()): an xdg_popup of `pspec_.owner`'s window, or of the main one.
    bool create_popup(const host::PopupSpec& spec);
    void place(const host::PopupSpec& spec);
    xdg_positioner* positioner(const host::PopupSpec& spec);
    bool make_popup_role(const host::PopupSpec& spec);
    void drop_popup_role();
    void unstack_popup();
    WlChild* popup_below() const;
    void on_popup_configure() {}
    void on_popup_done();
    void on_raise_token(xdg_activation_token_v1* t, const char* token);
    bool              popup_mode_ = false;
    xdg_popup*        xpopup_ = nullptr;
    host::PopupSpec   pspec_{};
    WlChild*          below_ = nullptr;   // the popup this one is a child of; null: of the window
    float             below_x_ = 0.0f, below_y_ = 0.0f;   // ...and where that one was when this was placed
    uint32_t          reposition_token_ = 0;

    void apply_scale();
    void apply_size(int lw, int lh);
    void on_xdg_configure(uint32_t serial);
    void on_toplevel_configure(int32_t w, int32_t h, wl_array* states);
    void on_frame_done()
    {
        frame_cb_ = nullptr;
        frame_pending_ = false;
        if (deferred_)
        {
            deferred_ = false;
            win_.wants_frame = true;
        }
    }
    void on_preferred(uint32_t s120)
    {
        if (!d_->have_fractional_ || !s120 || (int)s120 == scale120_)
            return;
        scale120_ = (int)s120;
        if (win_.configured)
            apply_scale();
    }
    void on_decor_configure(libdecor_configuration* cfg);

    static const wl_callback_listener kChildFrame;
    WaylandDisplay* d_;
    ChildSpec       spec_;
    Window          win_;
    wl_surface*     surface_ = nullptr;
    xdg_surface*    xs_ = nullptr;
    xdg_toplevel*   top_ = nullptr;
    wp_viewport*    vp_ = nullptr;
    wp_fractional_scale_v1* fs_ = nullptr;
    zxdg_toplevel_decoration_v1* deco_ = nullptr;
    libdecor_frame* frame_ = nullptr;
    wl_egl_window*  ew_ = nullptr;
    egl::Surface*   esurface_ = nullptr;
    wl_callback*    frame_cb_ = nullptr;
    bool            frame_pending_ = false, deferred_ = false;
    bool            interval_set_ = false;     // its swap interval is 0 (make_current())
    int             buffer_scale_want_ = 1, buffer_scale_set_ = 1;
    xdg_activation_token_v1* token_ = nullptr;   // raise()'s, until the compositor answers
    int             scale120_ = 120;
    int             cfg_w_ = 0, cfg_h_ = 0;
    std::vector<wl_output*> entered_;   // the outputs it is on
    uint32_t        state_ = 0;
};

const wl_callback_listener WlChild::kChildFrame = {
    [](void* c, wl_callback* cb, uint32_t) {
        wl_callback_destroy(cb);
        static_cast<WlChild*>(c)->on_frame_done();
    },
};

namespace {
WlChild* C(void* p) { return static_cast<WlChild*>(p); }

const xdg_surface_listener kChildXdgSurface = {
    [](void* c, xdg_surface*, uint32_t serial) { C(c)->on_xdg_configure(serial); },
};
const xdg_toplevel_listener kChildToplevel = {
    [](void* c, xdg_toplevel*, int32_t w, int32_t h, wl_array* st) { C(c)->on_toplevel_configure(w, h, st); },
    [](void* c, xdg_toplevel*) { C(c)->win_.close_requested = true; C(c)->win_.wants_frame = true; },
    [](void*, xdg_toplevel*, int32_t, int32_t) {},
    [](void*, xdg_toplevel*, wl_array*) {},
};
const xdg_surface_listener kPopupXdgSurface = {
    [](void* c, xdg_surface* xs, uint32_t serial) {
        xdg_surface_ack_configure(xs, serial);
        WlChild* p = C(c);
        p->win_.configured  = true;
        p->win_.wants_frame = true;
    },
};
const xdg_popup_listener kChildPopup = {
    [](void* c, xdg_popup*, int32_t, int32_t, int32_t, int32_t) { C(c)->on_popup_configure(); },
    [](void* c, xdg_popup*) { C(c)->on_popup_done(); },
    [](void*, xdg_popup*, uint32_t) {},   // repositioned (v3)
};
const xdg_activation_token_v1_listener kRaiseToken = {
    [](void* c, xdg_activation_token_v1* t, const char* token) { C(c)->on_raise_token(t, token); },
};
const wp_fractional_scale_v1_listener kChildFractional = {
    [](void* c, wp_fractional_scale_v1*, uint32_t s) { C(c)->on_preferred(s); },
};
// Which outputs it is on: the first is its screen.
const wl_surface_listener kChildSurface = {
    [](void* c, wl_surface*, wl_output* o) {
        C(c)->entered_.push_back(o);
        dil::screen::window_screen_changed();
    },
    [](void* c, wl_surface*, wl_output* o) {
        auto& e = C(c)->entered_;
        e.erase(std::remove(e.begin(), e.end(), o), e.end());
        dil::screen::window_screen_changed();
    },
    [](void*, wl_surface*, int32_t) {},
    [](void*, wl_surface*, uint32_t) {},
};
libdecor_frame_interface g_child_frame_iface = {
    [](libdecor_frame*, libdecor_configuration* cfg, void* c) { C(c)->on_decor_configure(cfg); },
    [](libdecor_frame*, void* c) { C(c)->win_.close_requested = true; C(c)->win_.wants_frame = true; },
    [](libdecor_frame*, void* c) { C(c)->win_.wants_frame = true; },
    [](libdecor_frame*, const char*, void*) {},
    nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr,
};
} // namespace

bool WlChild::create()
{
    WaylandDisplay& d = *d_;
    win_.scale = 1.0f;
    scale120_  = d.scale120_;
    surface_ = wl_compositor_create_surface(d.compositor_);
    wl_surface_add_listener(surface_, &kChildSurface, this);
    if (d.have_fractional_)
    {
        vp_ = wp_viewporter_get_viewport(d.viewporter_, surface_);
        fs_ = wp_fractional_scale_manager_v1_get_fractional_scale(d.fractional_mgr_, surface_);
        wp_fractional_scale_v1_add_listener(fs_, &kChildFractional, this);
    }
    cfg_w_ = std::max(1, spec_.width);
    cfg_h_ = std::max(1, spec_.height);
    if (d.decor_ctx_ && !spec_.frameless)
    {
        frame_ = d.decor_lib_->libdecor_decorate(d.decor_ctx_, (struct wl_surface*)surface_, &g_child_frame_iface, this);
        if (!frame_)
            return false;
        d.decor_lib_->libdecor_frame_set_title(frame_, spec_.title.c_str());
        d.decor_lib_->libdecor_frame_set_app_id(frame_, d.spec_.app_id.c_str());
        // The window of the Window it belongs to, else the main one; an independent one has none.
        libdecor_frame* parent = spec_.owner ? static_cast<WlChild*>(spec_.owner)->frame_ : d.decor_frame_;
        if (parent && !spec_.independent)
            d.decor_lib_->libdecor_frame_set_parent(frame_, parent);
        d.decor_lib_->libdecor_frame_map(frame_);
        for (int i = 0; i < 50 && !win_.configured; ++i)
        {
            wl::lib().wl_display_roundtrip(d.display_);
            d.decor_lib_->libdecor_dispatch(d.decor_ctx_, 0);
        }
    }
    else
    {
        xs_ = xdg_wm_base_get_xdg_surface(d.wm_base_, surface_);
        xdg_surface_add_listener(xs_, &kChildXdgSurface, this);
        top_ = xdg_surface_get_toplevel(xs_);
        xdg_toplevel_add_listener(top_, &kChildToplevel, this);
        xdg_toplevel_set_title(top_, spec_.title.c_str());
        xdg_toplevel_set_app_id(top_, d.spec_.app_id.c_str());
        xdg_toplevel* parent = d.decor_frame_ ? d.decor_lib_->libdecor_frame_get_xdg_toplevel(d.decor_frame_) : d.toplevel_;
        if (spec_.owner && static_cast<WlChild*>(spec_.owner)->top_)
            parent = static_cast<WlChild*>(spec_.owner)->top_;
        if (parent && !spec_.independent)
            xdg_toplevel_set_parent(top_, parent);
        if (d.deco_mgr_ && !spec_.frameless)
        {
            deco_ = zxdg_decoration_manager_v1_get_toplevel_decoration(d.deco_mgr_, top_);
            zxdg_toplevel_decoration_v1_set_mode(deco_, ZXDG_TOPLEVEL_DECORATION_V1_MODE_SERVER_SIDE);
        }
        wl_surface_commit(surface_);
        for (int i = 0; i < 50 && !win_.configured; ++i)
            wl::lib().wl_display_roundtrip(d.display_);
    }
    if (!win_.configured)
        return false;
    const dl::WaylandEgl& we = dl::WaylandEgl::get();
    ew_ = we.wl_egl_window_create((struct wl_surface*)surface_, std::max(1, win_.fb_w), std::max(1, win_.fb_h));
    if (!ew_)
        return false;
    esurface_ = d.egl_.create_window(ew_);
    return esurface_ != nullptr;
}

WlChild::~WlChild()
{
    WaylandDisplay& d = *d_;
    unstack_popup();
    d.children_.erase(std::remove(d.children_.begin(), d.children_.end(), this), d.children_.end());
    if (d.ptr_win_ == &win_) d.ptr_win_ = &d.win_;
    if (d.kb_win_ == &win_) d.kb_win_ = &d.win_;
    if (d.raise_wanted_ == this) d.raise_wanted_ = nullptr;
    // A drag over it, and touches down on it, are left pointing at nothing (review 2026-11-04).
    if (d.dnd_win_ == &win_) d.dnd_win_ = &d.win_;
    if (d.pinch_win_ == &win_) d.pinch_win_ = &d.win_;
    if (d.pen_win_ == &win_) d.pen_win_ = &d.win_;
    d.touches_.erase(std::remove_if(d.touches_.begin(), d.touches_.end(),
                                    [this](const WaylandDisplay::Touch& t) { return t.win == &win_; }),
                     d.touches_.end());
    // What still calls back with `this`: a frame callback not yet done, an activation token not yet given.
    if (frame_cb_) wl_callback_destroy(frame_cb_);
    if (token_) xdg_activation_token_v1_destroy(token_);
    if (esurface_) d.egl_.destroy_surface(esurface_);
    if (ew_) dl::WaylandEgl::get().wl_egl_window_destroy(ew_);
    if (frame_) d.decor_lib_->libdecor_frame_unref(frame_);
    if (xpopup_) xdg_popup_destroy(xpopup_);
    // Before its toplevel: a decoration outliving the toplevel is xdg-decoration's `orphaned` protocol
    // error, which ends the connection -- closing a Window under a server-side-decorating compositor
    // (KDE) took the app down with it.
    if (deco_) zxdg_toplevel_decoration_v1_destroy(deco_);
    if (top_) xdg_toplevel_destroy(top_);
    if (xs_) xdg_surface_destroy(xs_);
    if (vp_) wp_viewport_destroy(vp_);
    if (fs_) wp_fractional_scale_v1_destroy(fs_);
    if (surface_) wl_surface_destroy(surface_);
    wl::lib().wl_display_flush(d.display_);
}

void WlChild::apply_size(int lw, int lh)
{
    win_.logical_w = std::max(1, lw);
    win_.logical_h = std::max(1, lh);
    apply_scale();
}

void WlChild::apply_scale()
{
    const WaylandDisplay& d = *d_;
    int fw, fh;
    float scale;
    if (d.have_fractional_)
    {
        scale = (float)scale120_ / 120.0f;
        fw = (win_.logical_w * scale120_ + 60) / 120;
        fh = (win_.logical_h * scale120_ + 60) / 120;
        wl_surface_set_buffer_scale(surface_, 1);
        wp_viewport_set_destination(vp_, win_.logical_w, win_.logical_h);
    }
    else
    {
        const int s = std::max(1, (scale120_ + 119) / 120);
        scale = (float)s;
        fw = win_.logical_w * s;
        fh = win_.logical_h * s;
        buffer_scale_want_ = s;   // told with the first buffer of this size (swap())
    }
    if (fw != win_.fb_w || fh != win_.fb_h || scale != win_.scale)
    {
        win_.fb_w = fw;
        win_.fb_h = fh;
        win_.scale = scale;
        win_.resized = true;
        win_.wants_frame = true;
    }
    if (ew_)
        dl::WaylandEgl::get().wl_egl_window_resize(ew_, fw, fh, 0, 0);
    // A Window's window is opaque, as the main one: the compositor need not blend it, and need not draw
    // what it covers. A popup's is see-through round its content.
    if (!popup_mode_)
    {
        wl_region* r = wl_compositor_create_region(d.compositor_);
        wl_region_add(r, 0, 0, std::max(1, win_.logical_w), std::max(1, win_.logical_h));
        wl_surface_set_opaque_region(surface_, r);
        wl_region_destroy(r);
    }
}

void WlChild::on_toplevel_configure(int32_t w, int32_t h, wl_array* states)
{
    cfg_w_ = w;
    cfg_h_ = h;
    state_ = 0;
    for (uint32_t* s = (uint32_t*)states->data; (const char*)s < (const char*)states->data + states->size; ++s)
        if (*s < 32)   // as the main window's: a state past the bits is skipped
            state_ |= 1u << *s;
}

void WlChild::on_xdg_configure(uint32_t serial)
{
    xdg_surface_ack_configure(xs_, serial);
    win_.maximised  = (state_ & (1u << XDG_TOPLEVEL_STATE_MAXIMIZED)) != 0;
    win_.fullscreen = (state_ & (1u << XDG_TOPLEVEL_STATE_FULLSCREEN)) != 0;
    int w = cfg_w_, h = cfg_h_;
    if (w <= 0 || h <= 0)
    {
        w = win_.logical_w > 0 ? win_.logical_w : std::max(1, spec_.width);
        h = win_.logical_h > 0 ? win_.logical_h : std::max(1, spec_.height);
    }
    win_.configured = true;
    apply_size(w, h);
}

void WlChild::on_decor_configure(libdecor_configuration* cfg)
{
    WaylandDisplay& d = *d_;
    int w = 0, h = 0;
    libdecor_window_state st = LIBDECOR_WINDOW_STATE_NONE;
    const bool has = d.decor_lib_->libdecor_configuration_get_content_size(cfg, frame_, &w, &h);
    d.decor_lib_->libdecor_configuration_get_window_state(cfg, &st);
    if (!has || w <= 0 || h <= 0)
    {
        w = win_.logical_w > 0 ? win_.logical_w : std::max(1, spec_.width);
        h = win_.logical_h > 0 ? win_.logical_h : std::max(1, spec_.height);
    }
    win_.maximised  = (st & LIBDECOR_WINDOW_STATE_MAXIMIZED) != 0;
    win_.fullscreen = (st & LIBDECOR_WINDOW_STATE_FULLSCREEN) != 0;
    libdecor_state* state = d.decor_lib_->libdecor_state_new(w, h);
    d.decor_lib_->libdecor_frame_commit(frame_, state, cfg);
    d.decor_lib_->libdecor_state_free(state);
    // libdecor's frame is made of synchronized subsurfaces of ours: what it just set on them (the
    // shadow's input region, which leaves the content to us; the stacking) applies only when this
    // surface commits. Waiting for the next frame left it undone for as long as the window drew
    // nothing: the shadow, laid over the whole window, took the pointer, and DIL took that for libdecor's
    // own border and ignored it -- an app's rail and buttons were dead until the window was resized.
    wl_surface_commit(surface_);
    win_.configured = true;
    apply_size(w, h);
}

void WlChild::set_title(const std::string& t)
{
    if (frame_) d_->decor_lib_->libdecor_frame_set_title(frame_, t.c_str());
    else if (top_) xdg_toplevel_set_title(top_, t.c_str());
}
void WlChild::set_fullscreen(bool on)
{
    if (frame_) { if (on) d_->decor_lib_->libdecor_frame_set_fullscreen(frame_, nullptr); else d_->decor_lib_->libdecor_frame_unset_fullscreen(frame_); }
    else if (top_) { if (on) xdg_toplevel_set_fullscreen(top_, nullptr); else xdg_toplevel_unset_fullscreen(top_); }
}
void WlChild::set_maximised(bool on)
{
    if (frame_) { if (on) d_->decor_lib_->libdecor_frame_set_maximized(frame_); else d_->decor_lib_->libdecor_frame_unset_maximized(frame_); }
    else if (top_) { if (on) xdg_toplevel_set_maximized(top_); else xdg_toplevel_unset_maximized(top_); }
}
// As WaylandDisplay::set_size_limits() for the main window: the shell's min
// and max size, and a floating window outside them resized into them. (Not yet
// compiled or run on Linux.)
void WlChild::set_size_limits(int min_w, int min_h, int max_w, int max_h)
{
    min_w = std::max(0, min_w);
    min_h = std::max(0, min_h);
    max_w = max_w > 0 ? std::max(max_w, min_w) : 0;
    max_h = max_h > 0 ? std::max(max_h, min_h) : 0;
    if (frame_)
    {
        d_->decor_lib_->libdecor_frame_set_min_content_size(frame_, min_w, min_h);
        d_->decor_lib_->libdecor_frame_set_max_content_size(frame_, max_w, max_h);
    }
    else if (top_)
    {
        xdg_toplevel_set_min_size(top_, min_w, min_h);
        xdg_toplevel_set_max_size(top_, max_w, max_h);
    }
    win_.wants_frame = true;
    if (win_.maximised || win_.fullscreen || win_.logical_w <= 0 || win_.logical_h <= 0)
        return;
    int w = std::max(win_.logical_w, min_w), h = std::max(win_.logical_h, min_h);
    if (max_w > 0) w = std::min(w, max_w);
    if (max_h > 0) h = std::min(h, max_h);
    if (w != win_.logical_w || h != win_.logical_h)
        apply_size(w, h);
}

void WlChild::minimise()
{
    if (frame_) d_->decor_lib_->libdecor_frame_set_minimized(frame_);
    else if (top_) xdg_toplevel_set_minimized(top_);
}

void WlChild::raise()
{
    WaylandDisplay& d = *d_;
    if (!d.activation_ || !surface_ || popup_mode_)
        return;
    // No window of the app has the keyboard yet (the start): there is nothing to make a token with that a
    // compositor would honour. Asked again when one has it (on_keyboard_enter()).
    if (!d.win_.active || !d.keyboard_serial_)
    {
        d.raise_wanted_ = this;
        return;
    }
    d.raise_wanted_ = nullptr;
    if (token_)   // asked again before the last answer: that one is not wanted now
        xdg_activation_token_v1_destroy(token_);
    xdg_activation_token_v1* t = xdg_activation_v1_get_activation_token(d.activation_);
    token_ = t;
    xdg_activation_token_v1_add_listener(t, &kRaiseToken, this);
    const uint32_t serial = d.keyboard_serial_ ? d.keyboard_serial_ : d.last_pointer_serial;
    if (serial && d.seat_)
        xdg_activation_token_v1_set_serial(t, serial, d.seat_);
    if (wl_surface* focus = d.surface_for(d.kb_win_))
        xdg_activation_token_v1_set_surface(t, focus);
    xdg_activation_token_v1_set_app_id(t, d.spec_.app_id.c_str());
    xdg_activation_token_v1_commit(t);
    wl::lib().wl_display_flush(d.display_);
}

void WaylandDisplay::raise_wanted_now()
{
    if (WlChild* const c = raise_wanted_)
        c->raise();   // (it forgets the wish itself)
}

// The token came: the compositor is asked to bring this window forward with it.
void WlChild::on_raise_token(xdg_activation_token_v1* t, const char* token)
{
    WaylandDisplay& d = *d_;
    if (d.activation_ && token && surface_)
        xdg_activation_v1_activate(d.activation_, token, surface_);
    xdg_activation_token_v1_destroy(t);
    if (token_ == t)
        token_ = nullptr;
    wl::lib().wl_display_flush(d.display_);
}

// xdg-shell's popups are a stack: a new one is a child of the topmost one, and they go from the top down. Made
// a child of the window while a menu was up, a submenu had the compositor (GNOME) dismiss both. The one a new
// popup goes on: the topmost of the same window's. A tooltip is never one: it is taken down instead.
WlChild* WlChild::popup_below() const
{
    const std::vector<WlChild*>& s = d_->popup_stack_;
    for (size_t i = s.size(); i-- > 0;)
        if (s[i] != this && !s[i]->pspec_.passive && s[i]->pspec_.owner == pspec_.owner)
            return s[i];
    return nullptr;
}

// Off the stack, whatever is on top of it first (a parent menu closes before its submenu does): those still
// open are made again by their next place().
void WlChild::unstack_popup()
{
    std::vector<WlChild*>& s = d_->popup_stack_;
    while (std::find(s.begin(), s.end(), this) != s.end() && s.back() != this)
        s.back()->drop_popup_role();
    s.erase(std::remove(s.begin(), s.end(), this), s.end());
    below_ = nullptr;
}

// Where it goes, in the parent's window geometry (logical px): its top-left as a point, with its own size;
// what would leave the screen slides back onto it. The parent is the window or the popup below (frames are
// both in the window's pixels); the anchor stays inside the parent, as the protocol asks, and the rest of the
// way is the offset -- a submenu flipped to the left of its menu starts outside it.
xdg_positioner* WlChild::positioner(const host::PopupSpec& spec)
{
    WaylandDisplay& d = *d_;
    const float k  = 120.0f / (float)std::max(1, scale120_);
    below_x_ = below_ ? below_->pspec_.frame.x : 0.0f;
    below_y_ = below_ ? below_->pspec_.frame.y : 0.0f;
    int lx = (int)lroundf((spec.frame.x - below_x_) * k), ly = (int)lroundf((spec.frame.y - below_y_) * k);
    // A window libdecor frames: its window geometry is the frame's, title bar and all, and the positioner's
    // place is in it -- the content's point moved by where the content is in the frame. Left out, every popup
    // opened from it went up by the title bar's height: a Tools menu over its button instead of below it
    // (2026-12-20, GNOME).
    if (!below_)
    {
        libdecor_frame* frame = spec.owner ? static_cast<WlChild*>(spec.owner)->frame_ : d.decor_frame_;
        if (frame && d.decor_lib_->libdecor_frame_translate_coordinate)
        {
            int fx = lx, fy = ly;
            d.decor_lib_->libdecor_frame_translate_coordinate(frame, lx, ly, &fx, &fy);
            lx = fx;
            ly = fy;
        }
    }
    const int   ax = below_ ? std::max(0, std::min(lx, below_->win_.logical_w - 1)) : lx;
    const int   ay = below_ ? std::max(0, std::min(ly, below_->win_.logical_h - 1)) : ly;
    const int   lw = std::max(1, (int)lroundf(spec.frame.w * k)), lh = std::max(1, (int)lroundf(spec.frame.h * k));
    xdg_positioner* pos = xdg_wm_base_create_positioner(d.wm_base_);
    xdg_positioner_set_size(pos, lw, lh);
    xdg_positioner_set_anchor_rect(pos, ax, ay, 1, 1);
    if (ax != lx || ay != ly)
        xdg_positioner_set_offset(pos, lx - ax, ly - ay);
    xdg_positioner_set_anchor(pos, XDG_POSITIONER_ANCHOR_TOP_LEFT);
    xdg_positioner_set_gravity(pos, XDG_POSITIONER_GRAVITY_BOTTOM_RIGHT);
    xdg_positioner_set_constraint_adjustment(pos, XDG_POSITIONER_CONSTRAINT_ADJUSTMENT_SLIDE_X |
                                                      XDG_POSITIONER_CONSTRAINT_ADJUSTMENT_SLIDE_Y);
    win_.logical_w = lw;
    win_.logical_h = lh;
    return pos;
}

bool WlChild::make_popup_role(const host::PopupSpec& spec)
{
    WaylandDisplay& d = *d_;
    // A menu or a dialog goes under no tooltip: what tooltips are up come down, and are made again on top.
    if (!spec.passive)
        for (size_t i = d.popup_stack_.size(); i-- > 0;)
            if (i < d.popup_stack_.size() && d.popup_stack_[i]->pspec_.passive)
                d.popup_stack_[i]->drop_popup_role();
    below_ = popup_below();
    xdg_surface* parent = below_ ? below_->xs_ : d.xdg_surface_of(spec.owner);
    if (!parent)
        return false;
    d.popup_stack_.push_back(this);
    win_.configured = false;
    xs_ = xdg_wm_base_get_xdg_surface(d.wm_base_, surface_);
    xdg_surface_add_listener(xs_, &kPopupXdgSurface, this);
    xdg_positioner* pos = positioner(spec);
    xpopup_ = xdg_surface_get_popup(xs_, parent, pos);
    xdg_positioner_destroy(pos);
    xdg_popup_add_listener(xpopup_, &kChildPopup, this);
    wl_surface_commit(surface_);
    for (int i = 0; i < 50 && !win_.configured; ++i)
        wl::lib().wl_display_roundtrip(d.display_);
    return win_.configured;
}

void WlChild::drop_popup_role()
{
    unstack_popup();
    // A new xdg_surface may not be made for a surface with a buffer on it (xdg_wm_base: a client error):
    // unmapped first. Its frame callback may then never come -- dropped with it, or no frame would be
    // drawn again (review 2026-11-04).
    if (surface_)
    {
        wl_surface_attach(surface_, nullptr, 0, 0);
        wl_surface_commit(surface_);
    }
    if (frame_cb_)
    {
        wl_callback_destroy(frame_cb_);
        frame_cb_ = nullptr;
    }
    frame_pending_ = false;
    deferred_      = false;
    if (xpopup_) xdg_popup_destroy(xpopup_);
    if (xs_) xdg_surface_destroy(xs_);
    xpopup_ = nullptr;
    xs_     = nullptr;
    win_.wants_frame = true;
}

bool WlChild::create_popup(const host::PopupSpec& spec)
{
    WaylandDisplay& d = *d_;
    popup_mode_ = true;
    pspec_      = spec;
    // Drawn at the scale of the window it was opened from: its frame is in that window's pixels.
    scale120_   = d.scale120_of(spec.owner);
    win_.scale  = (float)scale120_ / 120.0f;
    win_.active = false;
    surface_ = wl_compositor_create_surface(d.compositor_);
    wl_surface_add_listener(surface_, &kChildSurface, this);
    if (d.have_fractional_)
        vp_ = wp_viewporter_get_viewport(d.viewporter_, surface_);
    // A tooltip lets every press through to what is under it.
    if (spec.passive)
    {
        wl_region* none = wl_compositor_create_region(d.compositor_);
        wl_surface_set_input_region(surface_, none);
        wl_region_destroy(none);
    }
    if (!make_popup_role(spec))
        return false;
    apply_size(win_.logical_w, win_.logical_h);
    const dl::WaylandEgl& we = dl::WaylandEgl::get();
    ew_ = we.wl_egl_window_create((struct wl_surface*)surface_, std::max(1, win_.fb_w), std::max(1, win_.fb_h));
    if (!ew_)
        return false;
    esurface_ = d.egl_.create_window(ew_);
    return esurface_ != nullptr;
}

void WlChild::place(const host::PopupSpec& spec)
{
    WaylandDisplay& d = *d_;
    const host::PopupSpec was = pspec_;
    pspec_ = spec;
    if (xpopup_ && was.frame.x == spec.frame.x && was.frame.y == spec.frame.y && was.frame.w == spec.frame.w &&
        was.frame.h == spec.frame.h && was.owner == spec.owner &&
        (!below_ || (below_->pspec_.frame.x == below_x_ && below_->pspec_.frame.y == below_y_)))
        return;
    if (d.wm_base_version_ >= 3 && was.owner == spec.owner && xpopup_)
    {
        xdg_positioner* pos = positioner(spec);
        xdg_popup_reposition(xpopup_, pos, ++reposition_token_);
        xdg_positioner_destroy(pos);
    }
    else
    {
        // An older shell: the popup made again on the same surface.
        drop_popup_role();
        if (!make_popup_role(spec))
            return;
        win_.remapped = true;
    }
    apply_size(win_.logical_w, win_.logical_h);
}

// The compositor took it down (its parent went): what is open in windows of their own closes.
void WlChild::on_popup_done()
{
    win_.configured = false;
    host::dismiss_popup_windows();
}

bool WaylandDisplay::popups()
{
    // DIL_INLINE_POPUPS=1: drawn over the window they were opened from, as before 2026-10-27.
    const char* v = getenv("DIL_INLINE_POPUPS");
    if (v && *v && *v != '0')
        return false;
    // Over a libdecor frame, its xdg_surface is needed; an old libdecor does not say it.
    return wm_base_ && (!decor_ctx_ || decor_lib_->libdecor_frame_get_xdg_surface);
}

xdg_surface* WaylandDisplay::xdg_surface_of(Child* owner)
{
    if (owner)
    {
        WlChild* c = static_cast<WlChild*>(owner);
        if (c->frame_)
            return decor_lib_->libdecor_frame_get_xdg_surface ? decor_lib_->libdecor_frame_get_xdg_surface(c->frame_)
                                                              : nullptr;
        return c->xs_;
    }
    if (decor_frame_)
        return decor_lib_->libdecor_frame_get_xdg_surface ? decor_lib_->libdecor_frame_get_xdg_surface(decor_frame_)
                                                          : nullptr;
    return xsurface_;
}

int WaylandDisplay::scale120_of(Child* owner)
{
    return owner ? static_cast<WlChild*>(owner)->scale120_ : scale120_;
}

std::unique_ptr<Child> WaylandDisplay::create_popup(const host::PopupSpec& spec)
{
    if (!first_configure_)
        return nullptr;
    std::unique_ptr<WlChild> c(new WlChild(this, ChildSpec{}));
    children_.push_back(c.get());
    if (!c->create_popup(spec))
        return nullptr;   // ~WlChild takes it off the list
    if (getenv("DIL_LOG_WINDOWS"))
        LOGI("popup surface %dx%d px at %.0f,%.0f of its parent", c->win_.fb_w, c->win_.fb_h, spec.frame.x,
             spec.frame.y);
    return c;
}

void WaylandDisplay::place_popup(Child& c, const host::PopupSpec& spec)
{
    static_cast<WlChild&>(c).place(spec);
}

// Where the window is on its output is the compositor's secret: what a popup may cover is any place the
// output could be, the window's own size from each of its edges; the positioner slides back what leaves it.
bool WaylandDisplay::work_area(Child* owner, const dil::Rect* at, dil::Rect& out)
{
    (void)at;   // no global coordinates to tell one output from another by
    const Window& w = owner ? static_cast<WlChild*>(owner)->win_ : win_;
    if (w.fb_w <= 0 || w.fb_h <= 0)
        return false;
    int ow = 0, oh = 0;
    const int i = screen_index_of(const_cast<Window*>(&w));
    if (i >= 0 && i < (int)outputs_.size())
    {
        ow = outputs_[(size_t)i].mode_w;
        oh = outputs_[(size_t)i].mode_h;
    }
    if (ow < w.fb_w || oh < w.fb_h)
    {
        ow = std::max(ow, 2 * w.fb_w);
        oh = std::max(oh, 2 * w.fb_h);
    }
    out = dil::Rect{ (float)(w.fb_w - ow), (float)(w.fb_h - oh), (float)(2 * ow - w.fb_w), (float)(2 * oh - w.fb_h) };
    return true;
}

std::unique_ptr<Child> WaylandDisplay::create_child(const ChildSpec& spec)
{
    if (!first_configure_)
        return nullptr;
    std::unique_ptr<WlChild> c(new WlChild(this, spec));
    children_.push_back(c.get());
    if (!c->create())
        return nullptr;   // ~WlChild takes it off the list
    return c;
}

wl_surface* WaylandDisplay::surface_for(Window* w)
{
    if (w == &win_)
        return surface_;
    for (WlChild* c : children_)
        if (&c->win_ == w)
            return c->surface_;
    return nullptr;
}

void WaylandDisplay::renew_children()
{
    for (WlChild* c : children_)
        c->interval_set_ = false;
}

void WaylandDisplay::rescale_children()
{
    if (have_fractional_)
        return;   // each window hears its own preferred scale
    for (WlChild* c : children_)
    {
        c->scale120_ = scale120_;
        c->apply_scale();
    }
}

Window* WaylandDisplay::window_for_surface(wl_surface* s)
{
    if (!s || s == surface_)
        return &win_;
    for (WlChild* c : children_)
        if (c->surface_ == s)
            return &c->win_;
    return &win_;
}

// The first output the window's surface entered.
int WaylandDisplay::screen_index_of(Window* w)
{
    const std::vector<wl_output*>* in = &entered_;
    for (WlChild* c : children_)
        if (&c->win_ == w)
            in = &c->entered_;
    if (in->empty())
        return 0;
    for (size_t i = 0; i < outputs_.size(); ++i)
        if (outputs_[i].o == in->front())
            return (int)i;
    return 0;
}

// A global gone. An output is a screen unplugged: it leaves Screen.screens, the
// outputs each window is on, and the scale taken from them -- it stayed in all
// three before (review 2026-11-04d). Other globals going (a seat, a manager) are
// not followed: compositors do not take those away from a running client.
void WaylandDisplay::on_global_remove(uint32_t name)
{
    for (size_t i = 0; i < outputs_.size(); ++i)
    {
        if (outputs_[i].global != name)
            continue;
        wl_output* gone = outputs_[i].o;
        outputs_.erase(outputs_.begin() + (long)i);
        auto drop = [gone](std::vector<wl_output*>& v) { v.erase(std::remove(v.begin(), v.end(), gone), v.end()); };
        drop(entered_);
        for (WlChild* c : children_)
            drop(c->entered_);
        if (wl_output_get_version(gone) >= WL_OUTPUT_RELEASE_SINCE_VERSION)
            wl_output_release(gone);
        else
            wl_output_destroy(gone);
        push_screens();
        dil::screen::window_screen_changed();
        on_output_scale(nullptr, 0);   // the scale from the outputs still entered
        return;
    }
}


//-----------------------------------------------------------------------------
// DIL's own title bar (decision 10, when there is neither xdg-decoration nor libdecor)
//-----------------------------------------------------------------------------
//
// A bar across the top of the window in the app's own window colour, the title, and close / maximise /
// minimise; a drag moves the window (xdg_toplevel.move), a double click maximises, the right button shows the
// compositor's window menu, and the window's edges resize it. What the screen lays out goes below it.

int WaylandDisplay::csd_button_at(float x, float y) const
{
    const float h = (float)csd_px();
    if (y < 0 || y >= h)
        return -1;
    const float bw = h * 1.3f;
    const float right = (float)win_.fb_w;
    for (int i = 0; i < 3; ++i)
        if (x >= right - bw * (float)(i + 1) && x < right - bw * (float)i)
            return i;
    return -1;
}

uint32_t WaylandDisplay::csd_edges(float x, float y) const
{
    if (win_.maximised || win_.fullscreen)
        return XDG_TOPLEVEL_RESIZE_EDGE_NONE;
    const float m = 6.0f * win_.scale;
    uint32_t e = 0;
    if (y < m) e |= XDG_TOPLEVEL_RESIZE_EDGE_TOP;
    if (y >= (float)win_.fb_h - m) e |= XDG_TOPLEVEL_RESIZE_EDGE_BOTTOM;
    if (x < m) e |= XDG_TOPLEVEL_RESIZE_EDGE_LEFT;
    if (x >= (float)win_.fb_w - m) e |= XDG_TOPLEVEL_RESIZE_EDGE_RIGHT;
    return e;
}

void WaylandDisplay::csd_motion()
{
    const int hover = csd_button_at(win_.in.x, win_.in.y);
    if (hover != csd_hover_)
    {
        csd_hover_ = hover;
        win_.wants_frame = true;
    }
}

bool WaylandDisplay::csd_pointer(uint32_t serial, uint32_t button, bool down)
{
    if (!csd_ || !toplevel_)
        return false;
    const float x = win_.in.x, y = win_.in.y;
    const uint32_t edges = csd_edges(x, y);
    const bool in_bar = y >= 0 && y < (float)csd_px();
    // The release of a press the bar took, wherever it is let go; one of a press
    // the content had goes to the content, even let go over the bar -- swallowed
    // there, a slider dragged up into the bar was held for good (review 2026-11-04e).
    if (!down)
    {
        const bool mine = csd_pressed_ & (1u << (button & 31));
        csd_pressed_ &= ~(1u << (button & 31));
        return mine;
    }
    // A move or resize the bar starts may end with the compositor keeping the
    // release: each press says afresh whose its release is.
    if (!in_bar && edges == XDG_TOPLEVEL_RESIZE_EDGE_NONE)
    {
        csd_pressed_ &= ~(1u << (button & 31));
        return false;
    }
    csd_pressed_ |= 1u << (button & 31);
    if (button == kBtnLeft && edges != XDG_TOPLEVEL_RESIZE_EDGE_NONE)
    {
        xdg_toplevel_resize(toplevel_, seat_, serial, edges);
        return true;
    }
    if (button == kBtnRight && in_bar)
    {
        xdg_toplevel_show_window_menu(toplevel_, seat_, serial, (int)(x / win_.scale), (int)(y / win_.scale));
        return true;
    }
    if (button != kBtnLeft)
        return in_bar;
    switch (csd_button_at(x, y))
    {
    case 0: win_.close_requested = true; return true;
    case 1: set_maximised(!win_.maximised); return true;
    case 2: minimise(); return true;
    default: break;
    }
    const double now = now_seconds();
    if (csd_last_click_ >= 0.0 && now - csd_last_click_ < 0.4)
    {
        csd_last_click_ = -1.0;
        set_maximised(!win_.maximised);
        return true;
    }
    csd_last_click_ = now;
    xdg_toplevel_move(toplevel_, seat_, serial);
    return true;
}

void WaylandDisplay::draw_titlebar(dil::DrawList& dl, uint32_t bg)
{
    if (!csd_)
        return;
    const float h = (float)csd_px(), w = (float)win_.fb_w;
    // The bar: the window colour, a shade towards grey; the text and glyphs in black or white by its lightness.
    const int r = (int)(bg & 0xFF), g = (int)((bg >> 8) & 0xFF), b = (int)((bg >> 16) & 0xFF);
    const bool dark = r * 299 + g * 587 + b * 114 < 128000;
    auto shade = [&](int c, int by) { return std::max(0, std::min(255, c + (dark ? by : -by))); };
    const uint32_t bar = 0xFF000000u | ((uint32_t)shade(b, 14) << 16) | ((uint32_t)shade(g, 14) << 8) | (uint32_t)shade(r, 14);
    const uint32_t ink = dark ? 0xFFEEEEEEu : 0xFF202020u;
    const uint32_t hot = dark ? 0x30FFFFFFu : 0x20000000u;
    dl.add_rect_filled(dil::Vec2(0, 0), dil::Vec2(w, h), bar);
    dl.add_rect_filled(dil::Vec2(0, h - 1.0f), dil::Vec2(w, h), dark ? 0x40FFFFFFu : 0x30000000u);
    const float bw = h * 1.3f;
    for (int i = 0; i < 3; ++i)
    {
        const float x0 = w - bw * (float)(i + 1), cx = x0 + bw * 0.5f, cy = h * 0.5f, s = h * 0.16f;
        if (csd_hover_ == i)
            dl.add_rect_filled(dil::Vec2(x0, 0), dil::Vec2(x0 + bw, h - 1.0f), i == 0 ? 0xFF2B11C4u : hot);
        const uint32_t c = csd_hover_ == 0 && i == 0 ? 0xFFFFFFFFu : ink;
        const float t = std::max(1.0f, win_.scale);
        if (i == 0)
        {
            dl.add_line(dil::Vec2(cx - s, cy - s), dil::Vec2(cx + s, cy + s), c, t);
            dl.add_line(dil::Vec2(cx - s, cy + s), dil::Vec2(cx + s, cy - s), c, t);
        }
        else if (i == 1)
            dl.add_rect(dil::Vec2(cx - s, cy - s), dil::Vec2(cx + s, cy + s), c, 0.0f, t);
        else
            dl.add_line(dil::Vec2(cx - s, cy + s * 0.6f), dil::Vec2(cx + s, cy + s * 0.6f), c, t);
    }
    if (dil::font::Face* f = dil::font::default_face())
    {
        const float px = h * 0.42f;
        const std::string& title = title_;
        dl.push_clip(dil::Vec2(0, 0), dil::Vec2(w - bw * 3.0f - h * 0.3f, h));
        dil::font::draw(&dl, f, px, dil::Vec2(h * 0.4f, (h - px) * 0.5f), ink, title.c_str(), title.c_str() + title.size());
        dl.pop_clip();
    }
}

//-----------------------------------------------------------------------------
// The window
//-----------------------------------------------------------------------------

void WaylandDisplay::set_title(const std::string& title)
{
    title_ = title;
    win_.wants_frame = true;
    if (decor_frame_)
        decor_lib_->libdecor_frame_set_title(decor_frame_, title.c_str());
    else if (toplevel_)
        xdg_toplevel_set_title(toplevel_, title.c_str());
}

void WaylandDisplay::set_fullscreen(bool on)
{
    if (decor_frame_)
    {
        if (on)
            decor_lib_->libdecor_frame_set_fullscreen(decor_frame_, nullptr);
        else
            decor_lib_->libdecor_frame_unset_fullscreen(decor_frame_);
    }
    else if (toplevel_)
    {
        if (on)
            xdg_toplevel_set_fullscreen(toplevel_, nullptr);
        else
            xdg_toplevel_unset_fullscreen(toplevel_);
    }
}

void WaylandDisplay::set_maximised(bool on)
{
    if (decor_frame_)
    {
        if (on)
            decor_lib_->libdecor_frame_set_maximized(decor_frame_);
        else
            decor_lib_->libdecor_frame_unset_maximized(decor_frame_);
    }
    else if (toplevel_)
    {
        if (on)
            xdg_toplevel_set_maximized(toplevel_);
        else
            xdg_toplevel_unset_maximized(toplevel_);
    }
}

void WaylandDisplay::clamp_to_limits(int& w, int& h) const
{
    w = std::max(w, limit_min_w_);
    h = std::max(h, limit_min_h_);
    if (limit_max_w_ > 0)
        w = std::min(w, std::max(limit_max_w_, limit_min_w_));
    if (limit_max_h_ > 0)
        h = std::min(h, std::max(limit_max_h_, limit_min_h_));
}

// ApplicationWindow's limits as the shell's min and max size (both take effect with the surface's next
// commit, the frame this asks for); a floating window outside them is resized into them, since the
// compositor only stops the user's drags. (Not yet compiled or run on Linux.)
void WaylandDisplay::set_size_limits(int min_w, int min_h, int max_w, int max_h)
{
    limit_min_w_ = std::max(0, min_w);
    limit_min_h_ = std::max(0, min_h);
    limit_max_w_ = max_w > 0 ? std::max(max_w, limit_min_w_) : 0;
    limit_max_h_ = max_h > 0 ? std::max(max_h, limit_min_h_) : 0;
    if (decor_frame_)
    {
        decor_lib_->libdecor_frame_set_min_content_size(decor_frame_, limit_min_w_, limit_min_h_);
        decor_lib_->libdecor_frame_set_max_content_size(decor_frame_, limit_max_w_, limit_max_h_);
    }
    else if (toplevel_)
    {
        xdg_toplevel_set_min_size(toplevel_, limit_min_w_, limit_min_h_);
        xdg_toplevel_set_max_size(toplevel_, limit_max_w_, limit_max_h_);
    }
    if (!first_configure_ || win_.maximised || win_.fullscreen)
    {
        win_.wants_frame = true;
        return;
    }
    int w = win_.logical_w, h = win_.logical_h;
    clamp_to_limits(w, h);
    if (w != win_.logical_w || h != win_.logical_h)
    {
        floating_w_ = w;
        floating_h_ = h;
        if (decor_frame_)
        {
            // libdecor sizes its frame from the state committed: a new one, outside a configure.
            libdecor_state* state = decor_lib_->libdecor_state_new(w, h);
            decor_lib_->libdecor_frame_commit(decor_frame_, state, nullptr);
            decor_lib_->libdecor_state_free(state);
        }
        apply_size(w, h);
    }
    win_.wants_frame = true;
}

// A token for a program about to be started (dil_desktop_linux.h): asked with the last key's or button's
// serial and the window that has the keyboard, as raise() asks for its own, and waited for -- the
// compositor answers a token request at once, so two round trips at most.
std::string WaylandDisplay::launch_token()
{
    const uint32_t serial = keyboard_serial_ ? keyboard_serial_ : last_pointer_serial;
    if (!activation_ || !serial || !seat_)
        return std::string();
    struct Got
    {
        std::string token;
        bool        done = false;
    } got;
    static const xdg_activation_token_v1_listener kLaunchToken = {
        [](void* g, xdg_activation_token_v1*, const char* token) {
            Got& to = *static_cast<Got*>(g);
            if (token)
                to.token = token;
            to.done = true;
        },
    };
    xdg_activation_token_v1* t = xdg_activation_v1_get_activation_token(activation_);
    xdg_activation_token_v1_add_listener(t, &kLaunchToken, &got);
    xdg_activation_token_v1_set_serial(t, serial, seat_);
    if (wl_surface* focus = surface_for(kb_win_))
        xdg_activation_token_v1_set_surface(t, focus);
    xdg_activation_token_v1_commit(t);
    for (int i = 0; i < 2 && !got.done; ++i)
        if (wl::lib().wl_display_roundtrip(display_) < 0)
            break;
    xdg_activation_token_v1_destroy(t);
    return got.token;
}

void WaylandDisplay::raise(const std::string& token)
{
    if (activation_ && !token.empty() && surface_)
    {
        xdg_activation_v1_activate(activation_, token.c_str(), surface_);
        wl::lib().wl_display_flush(display_);
    }
}

void WaylandDisplay::minimise()
{
    if (decor_frame_)
        decor_lib_->libdecor_frame_set_minimized(decor_frame_);
    else if (toplevel_)
        xdg_toplevel_set_minimized(toplevel_);
}

void WaylandDisplay::shutdown()
{
    if (g_wl == this)
    {
        g_wl = nullptr;
        dil::set_drag_out_host(nullptr);
    }
    if (g_screens_wl == this)
    {
        g_screens_wl = nullptr;
        dil::screen::set_window_screen_hooks(nullptr, nullptr);
    }
    if (!display_)
        return;
    // The export goes before the surface it names (see on_global).
    if (exported_)
        zxdg_exported_v2_destroy(exported_);
    exported_ = nullptr;
    if (esurface_)
        egl_.destroy_surface(esurface_);
    esurface_ = nullptr;
    if (egl_window_)
        dl::WaylandEgl::get().wl_egl_window_destroy(egl_window_);
    egl_window_ = nullptr;
    egl_.destroy();
    if (decor_frame_)
        decor_lib_->libdecor_frame_unref(decor_frame_);
    decor_frame_ = nullptr;
    if (decor_ctx_)
        decor_lib_->libdecor_unref(decor_ctx_);
    decor_ctx_ = nullptr;
    // Before the toplevel, as a Window element's (~WlChild): a decoration outliving its toplevel is
    // xdg-decoration's `orphaned` error. The viewport and the fractional scale go before their surface.
    if (deco_)
        zxdg_toplevel_decoration_v1_destroy(deco_);
    deco_ = nullptr;
    if (viewport_)
        wp_viewport_destroy(viewport_);
    viewport_ = nullptr;
    if (fractional_)
        wp_fractional_scale_v1_destroy(fractional_);
    fractional_ = nullptr;
    if (toplevel_)
        xdg_toplevel_destroy(toplevel_);
    if (xsurface_)
        xdg_surface_destroy(xsurface_);
    if (surface_)
        wl_surface_destroy(surface_);
    toplevel_ = nullptr;
    xsurface_ = nullptr;
    surface_  = nullptr;
    wl::lib().wl_display_flush(display_);
    wl::lib().wl_display_disconnect(display_);
    display_ = nullptr;
}

std::unique_ptr<Display> create_wayland_display() { return std::unique_ptr<Display>(new WaylandDisplay); }

} // namespace lx
} // namespace desktop
} // namespace dil
