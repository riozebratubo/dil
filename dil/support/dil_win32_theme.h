// The Windows system theme, read without WinRT: dark
// mode, the text-size setting and the accent colour come from the registry keys
// Settings writes, the title bar's dark mode from DWM. A host re-reads on
// WM_SETTINGCHANGE / WM_THEMECHANGED / WM_DWMCOLORIZATIONCOLORCHANGED, which is
// how a running app restyles when the person flips a switch in Settings.
#pragma once

#if defined(_WIN32)

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

namespace dil {
namespace desktop {
namespace win32 {

struct SystemTheme
{
    bool     dark       = false;   // Settings > Personalisation > Colours > "Choose your mode" (apps)
    float    text_scale = 1.0f;    // Settings > Accessibility > Text size, 1.0 to 2.25
    bool     reduce_motion = false;   // Settings > Accessibility > Visual effects > "Animation effects" off
    unsigned accent     = 0;       // packed dil::Color (0xAABBGGRR), 0 if unreadable
    // The shades Windows made of it (Explorer\Accent\AccentPalette): Light3,
    // Light2, Light1, the accent, Dark1, Dark2, Dark3, packed the same way; all
    // 0 if unreadable. What the Fluent style's accent fills are drawn in.
    unsigned accent_palette[7] = {};
};

SystemTheme read_system_theme();

// The title bar (and the frame) in the dark variant, or back. Windows 10 20H1
// and later; a no-op where DWM does not know the attribute.
void set_title_bar_dark(HWND hwnd, bool dark);

} // namespace win32
} // namespace desktop
} // namespace dil

#endif // _WIN32
