// dil::platform on Linux: the desktop's services over D-Bus.
//
// One `Services` object holds a session-bus connection (dil/support/dil_dbus.h) and speaks, through it:
//
//   org.freedesktop.portal.Settings      dark mode, accent colour, contrast, text scale -- read at start and
//                                        followed live (SettingChanged)
//   org.freedesktop.portal.FileChooser   the Open and Save dialogs behind dil_pick.h
//   org.freedesktop.portal.OpenURI       Dil.openUrlExternally and open-with; xdg-open when no portal answers
//   org.freedesktop.portal.Inhibit       keep-awake
//   org.freedesktop.secrets              dil::secret, over the Secret Service ("plain" session)
//   org.freedesktop.Application          single instance: the app owns its id on the bus; a second launch
//                                        hands its arguments over and exits
//   org.freedesktop.FileManager1         share: Save As, then ShowItems
//
// The host drives it like dil_dbus: poll() fd() for POLLIN, call dispatch() when it fires (or when
// next_timeout_ms() has passed), and wires it in once:
//
//     static dil::platform::linuxsvc::Services svc;
//     std::string err;
//     if (svc.start(DIL_LINUX_APP_ID, err)) {
//         svc.set_theme_callback([](const Theme& t) { /* dil::desktop::set_dark(t.dark) ...; wake */ });
//         svc.set_open_callback([](const std::vector<std::string>&, const std::string& token) { /* raise */ });
//         svc.install();                              // pick, share, open-file, secret, locations hooks
//         if (!svc.acquire_single_instance(args)) return 0;   // handed over to the first instance
//     }
//     // loop: pollfd{svc.fd(), POLLIN}; on readable or timeout: svc.dispatch();
//
// Answers to the pickers run through dil::post(), never inside the call, as on every other host. The
// secret calls are blocking and thread-safe (their own connection and a lock); everything else is
// for the frame thread.
#pragma once

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "dil/platform/dil_platform.h"
#include "dil/runtime/dil_pick.h"
#include "dil/support/dil_dbus.h"

namespace dil {
namespace platform {
namespace linuxsvc {

// What the desktop says about its look, in dil::desktop's terms.
struct Theme
{
    bool     dark          = false;
    bool     high_contrast = false;
    float    text_scale    = 1.0f;   // GNOME's text-scaling-factor, 1.0 elsewhere
    bool     reduce_motion = false;  // GNOME's enable-animations off
    unsigned accent        = 0;      // packed dil::Color (0xAABBGGRR), 0 when the desktop has none
    unsigned accent_palette[7] = {}; // Light3, Light2, Light1, the accent, Dark1, Dark2, Dark3; 0 without an accent
};

// The accent's seven shades (what dil_win32_theme.cpp reads from Windows), by mixing with white and black.
void accent_shades(unsigned accent, unsigned out[7]);

// StandardLocation number -> a folder, from the text of ~/.config/user-dirs.dirs (xdg-user-dir
// semantics: XDG_DOWNLOAD_DIR="$HOME/Downloads"). Empty for a kind with no entry.
std::vector<std::string> locations_from_user_dirs(const std::string& file_text, const std::string& home, int kind);

// "file:///a%20b" -> "/a b". False for any other scheme.
bool        path_from_file_uri(const std::string& uri, std::string& path);
std::string file_uri_from_path(const std::string& path);

class Services
{
public:
    Services();
    ~Services();
    Services(const Services&)            = delete;
    Services& operator=(const Services&) = delete;

    // Connects to the session bus ($DBUS_SESSION_BUS_ADDRESS) or to `address`, and reads the theme. `app_id`
    // is the reverse-DNS id (the Wayland app_id, the .desktop file, the bus name). False with `err` when
    // there is no bus; everything below then answers "unavailable" and the host carries on.
    bool start(const std::string& app_id, std::string& err, const std::string& address = std::string());
    bool running() const;

    // The loop.
    int  fd() const;
    bool dispatch();
    int  next_timeout_ms() const;
    dbus::Connection& bus();

    // ---- Settings -------------------------------------------------------
    const Theme& theme() const;
    // Called (from dispatch()) when the desktop changes dark mode, accent, contrast or text scale.
    void set_theme_callback(std::function<void(const Theme&)> cb);
    // The blocking read of one setting; `value` is the unwrapped variant.
    bool read_setting(const std::string& ns, const std::string& key, dbus::Value& value);

    // ---- Windows --------------------------------------------------------
    // "wayland:<xdg-foreign handle>" or "x11:<xid in hex>", or empty: what the portals take as parent_window.
    void set_parent_window(const std::string& handle);

    // ---- Files ----------------------------------------------------------
    bool open_file(const platform::OpenRequest& q, platform::PickDone done);
    bool save_file(const platform::SaveRequest& q, platform::PickDone done);
    // OpenFile in directory mode: the folder itself, nothing copied.
    bool pick_folder(const platform::FolderRequest& q, platform::PickDone done);
    // Save As, then FileManager1.ShowItems on what was written.
    bool share_file(const std::string& absolute_path, const std::string& mime, const std::string& title);

    // ---- Opening --------------------------------------------------------
    // The OpenURI portal; xdg-open (no shell) when it is not there or says no. True once something was started.
    bool open_url(const std::string& url);
    bool open_local_file(const std::string& path);

    // ---- Keep awake -----------------------------------------------------
    void set_keep_awake(bool on, const std::string& reason = "DIL app");
    bool keep_awake() const;

    // ---- Single instance and open-with ----------------------------------
    // Owns `app_id` on the bus. True: this is the first instance (and now answers org.freedesktop.Application).
    // False: another owns it; `args` (paths or URIs, plus the xdg-activation token from the environment) were
    // handed to it -- an empty list calls Activate -- and this process should exit. True as well when there is
    // no bus (each launch is its own instance).
    // `hand_over` false: another instance owning it is not a reason to exit -- this one runs on, unnamed (an
    // app that is not single-instance but takes links, so a link still reaches the one that owns the name).
    bool acquire_single_instance(const std::vector<std::string>& args, bool hand_over = true);
    // The first instance was asked to open files (each already passed to dil::platform::deliver_open_file)
    // or to come to the front: the callback raises the window with the activation token when there is one.
    void set_open_callback(std::function<void(const std::vector<std::string>& paths,
                                              const std::string& activation_token)> cb);

    // ---- Secrets --------------------------------------------------------
    // The key is kept in the keyring, under {application: app id, key: key_name, id: <random>}; the blob
    // handed back is only that id, useless without the keyring.
    // Whether the first call may start the keyring service (the bus activates gnome-keyring or kwallet on
    // demand): on by default; a test with no keyring on its bus turns it off.
    void set_secret_autostart(bool on);
    bool secret_available();
    bool secret_seal(const std::string& key_name, const std::string& plain, std::string& sealed);
    bool secret_open(const std::string& key_name, const std::string& sealed, std::string& plain);

    // ---- Wiring ---------------------------------------------------------
    // Makes this the object the process-wide hooks reach: dil::platform's pick, share and open-file hooks,
    // dil::secret, standard_locations() and the open-url hook. Call once. (Keep-awake is the host's: it owns
    // the lifecycle rule, and calls set_keep_awake().)
    void install();

    struct Impl;

private:
    std::unique_ptr<Impl> d;
};

// The installed one, null before install().
Services* installed();

// dil_app(... CAMERA): capture_photo() through V4L2 (dil_camera_v4l2.h), bus or not. The
// host calls it after Services::install(), whose pick hooks would leave the camera out.
// Nothing without CAMERA.
void install_camera();

// The name of the app's .desktop file, without ".desktop": what a launcher or
// dock matches the app by (com.canonical.Unity.LauncherEntry, dil::taskbar_progress).
// The Linux manifest's "desktop_id" when it has one (the host sets it), else
// dil::platform::app_id().
void        set_desktop_id(const std::string& id);
std::string desktop_id();

// What dil::platform::start_on_screen() asked for, for the host opening the
// main window. False when nothing was.
bool start_screen(ScreenRect& out);

} // namespace linuxsvc
} // namespace platform
} // namespace dil
