// DIL platform support: desktop.
//
// The desktop counterpart of dil_android.h, for a host that shows a phone
// screen in a window -- the preview. Android reports its insets and density;
// here they are whatever the host says the simulated device has, so a layout
// meets the same safe area and the same scale it would on the phone.
//
// Two scales are in play. The simulated device has a density, standing in for
// AConfiguration_getDensity(), and a zoom maps its pixels onto the window's, so
// a 2712 px tall phone fits on a 1440 px monitor. Zoom changes how big
// everything looks, never the layout in dp: scale() folds it in, and
// safe_area() shrinks the insets by it.
//
// Built into dil_support for every host that is not Android. The clipboard is
// the one platform call in it, so a non-Windows desktop build simply has none.
#pragma once

#include "dil/runtime/dil.h"
#include "dil/runtime/dil_screen.h"

namespace dil {
class TextInput;
class DrawList;
}

namespace dil {
namespace desktop {

// Simulated device pixels covered by system bars and cutouts on each edge.
struct Insets
{
    int left = 0, top = 0, right = 0, bottom = 0;

    bool empty() const { return left == 0 && top == 0 && right == 0 && bottom == 0; }
};

void   set_insets(int left, int top, int right, int bottom);
Insets insets();

// A hash (FNV-1a, folded into `seed`) of everything a frame's draw list will put on
// screen: its vertices, indices and commands. The Window elements' hosts ask it to
// tell a frame that drew nothing new from one that did, and leave the window alone
// for the first. The commands go in field by field: a DrawCmd has about twenty bytes
// of padding, which a copy made from a stack temporary carries along as whatever it
// held, so hashing the object's bytes could call two identical frames different.
uint64_t hash_draw_list(uint64_t seed, const dil::DrawList& dl);

// Dots per inch of the simulated display, as Android reports it: 160 is scale
// 1, and the moto g86's 450 is scale 2.8125. Values outside 120..1280 fall back
// to 160, as they do in the Android host.
void set_density(int dpi);
int  density();

// A real desktop window instead of a simulated phone: 1 dp is
// 0.75 x 1/96 inch (the desktop factor: Material's phone metrics are too big at
// Windows' 1/96), so a 48 dp button is 36 px at 100 % scaling, and the density
// Screen.* reports follows the monitor's DPI.
// Equivalent to set_density(dpi * 160 / 96 * desktop_factor()) with a zoom of 1 and no insets,
// except that the physical size (Screen.pixelDensity) is the monitor's own.
// Call again whenever the window moves to a monitor of another DPI.
void set_real_display(int dpi);

// How big a dp is on a real display, as a share of 1/96 in: the Windows scale
// factor times this is the UI's scale. 0.8 unless the style's Theme says
// otherwise (Theme.desktopScale, which the Windows host passes on every frame);
// clamped to 0.25..4. The next set_real_display() takes it.
void  set_desktop_factor(float factor);
float desktop_factor();

// Window pixels per simulated device pixel; 1 shows the device 1:1.
void  set_zoom(float z);
float zoom();

// density / 160 * zoom: what to hand dil::begin_fullscreen() as its scale.
float scale();

// Where the simulated device's screen is drawn, in window pixels. A host that
// shows the device alongside anything else -- the preview's side panel -- sets
// it; the default, an empty rect, means the whole viewport, which is what a
// host that shows nothing but the device wants.
void set_screen(Rect window_rect);
Rect screen();

// screen() minus the insets, zoomed: the area a component is laid out into.
// Hand it to dil::begin_fullscreen(), or to dil::begin_region() when the device
// is only part of the window. Falls back to the whole screen if the insets
// would leave nothing to draw into.
Rect safe_area();

//-----------------------------------------------------------------------------
// The platform, as a .dil reads it
//-----------------------------------------------------------------------------
//
// The desktop's feeding of dil/runtime/dil_screen.h, as dil::android's is the
// phone's: Screen.* is the simulated device, not the monitor.

// Loads Windows' UI face (Segoe UI) as DIL's default at `default_px`, and teaches
// the font system where the system fonts are: "sans-serif" is Segoe UI, "serif"
// Georgia, "monospace" Consolas, and any other family is looked for in the
// Fonts folders by its name. False when no face could be read. Windows only.
bool use_system_fonts(float default_px);

// Only the last-resort faces of use_system_fonts(): a face for a character no
// loaded face has -- kana, Hangul, Hebrew, Arabic, the Indic scripts, Thai,
// symbols -- for a host that installs its own default face and resolver, as the
// preview does. Windows only.
void use_system_fallback_fonts();

// The Fluent style's faces (STYLE fluent turns this on before the host loads its
// fonts): the sans-serif family becomes Segoe UI Variable, with Segoe UI
// Semibold for weight 600. Windows only; without Segoe UI Variable (Windows
// 10) the classic Segoe UI files stand in.
void use_fluent_faces(bool on);

// The system settings a phone has and a desktop does not, set by the host --
// the preview's --font-scale and --dark.
void set_font_scale(float scale);
void set_dark(bool dark);
void set_reduce_motion(bool reduce);

// The system accent colour, packed as dil::Color (0xAABBGGRR); Screen.accent.
void set_accent(unsigned packed_color);

// The shades Windows made of the accent, Light3..Dark3 (dil::screen::accent_shade()).
void set_accent_palette(const unsigned shades[7]);

// Pushes the simulated device into dil::screen, in dp: its screen() and
// insets, its density, the font scale and dark mode. Once a frame, after
// set_screen(); a frame where nothing moved dirties nothing.
void push_screen();

// Clipboard.text / Clipboard.setText() through the system clipboard, and
// Dil.openUrlExternally() through the shell (win32; elsewhere, nothing opens).
void install_platform_hooks();

// The common Open/Save dialogs as dil::platform's file pickers (dil_pick.h),
// in dil_desktop_pick.cpp: a host that wants them calls this beside
// install_platform_hooks() (the preview does). Windows only; a no-op elsewhere.
void install_pick_hooks();

// The window's lifecycle into dil::app: focused is active, unfocused inactive,
// minimised suspended -- and leaving active flushes the settings store.
void set_lifecycle(app::State s);

// The input method (IMM32 on Windows), which the host drives: an editor that takes
// or gives up active focus, and the once-a-frame poll while it has it. A host with
// no input method, the preview, installs none, and typing is key events only.
struct ImeHooks
{
    void (*show)(TextInput& editor) = nullptr;
    void (*hide)(TextInput& editor) = nullptr;
    void (*poll)(TextInput& editor) = nullptr;
    // The editor changed its own text, selection or composing state under the input method (an edit it would not
    // take, a programmatic change): iOS re-reads its mirror. `restart` is Android's flag for the same moment.
    void (*update)(TextInput& editor, bool restart) = nullptr;
};
void set_ime_hooks(const ImeHooks& hooks);

// Where `persist property` keeps its values. A host that never calls this
// keeps them in memory for the run only, which is what a screenshot test
// wants: nothing from an earlier run changes what it sees.
void open_settings(const std::string& path);

// Where an Image looks for a source it was given at run time. The preview adds
// the directory of each .dil it shows, so a source is spelled relative to the
// file that names it -- the same string the APK's assets are packed under.
// Roots are searched in the order they were added.
void add_asset_root(const std::string& dir);

const std::vector<std::string>& asset_roots();

// The app's assets as one block the linker put in the executable (the pak
// dilc --pack-assets writes, embedded as the DILASSETS resource): read_asset()
// and map_asset() look here before the roots, and map_asset() hands out
// pointers into it, so a bundled font is never copied. The block must outlive
// the process.
void set_embedded_assets(const void* data, size_t size);

} // namespace desktop
} // namespace dil
