#include "dil/support/dil_win32_theme.h"

#if defined(_WIN32)

#include <dwmapi.h>

#ifdef _MSC_VER
#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "advapi32.lib")
#endif

namespace dil {
namespace desktop {
namespace win32 {

namespace {

bool read_dword(const wchar_t* subkey, const wchar_t* name, DWORD& out)
{
    DWORD size = sizeof(DWORD), type = 0, value = 0;
    if (::RegGetValueW(HKEY_CURRENT_USER, subkey, name, RRF_RT_REG_DWORD, &type, &value, &size) != ERROR_SUCCESS)
        return false;
    out = value;
    return true;
}

} // namespace

SystemTheme read_system_theme()
{
    SystemTheme t;
    DWORD       v = 0;

    // 0 = dark, 1 = light. Absent (an older Windows): light.
    if (read_dword(L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize", L"AppsUseLightTheme", v))
        t.dark = v == 0;

    // A percentage, 100 to 225.
    if (read_dword(L"Software\\Microsoft\\Accessibility", L"TextScaleFactor", v) && v >= 100 && v <= 225)
        t.text_scale = (float)v / 100.0f;

    // "Animation effects": off is the system's reduce motion.
    BOOL anim = TRUE;
    if (::SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &anim, 0))
        t.reduce_motion = anim == FALSE;

    // AccentColor is 0xAABBGGRR, the packing dil::Color uses.
    if (read_dword(L"Software\\Microsoft\\Windows\\DWM", L"AccentColor", v))
        t.accent = (unsigned)v | 0xFF000000u;
    else
    {
        DWORD color = 0;
        BOOL  opaque = FALSE;
        if (SUCCEEDED(::DwmGetColorizationColor(&color, &opaque)))
        {
            // 0xAARRGGBB -> 0xFFBBGGRR
            t.accent = 0xFF000000u | ((color & 0xFF) << 16) | (color & 0xFF00) | ((color >> 16) & 0xFF);
        }
    }

    // Eight RGBA quads, the eighth unused; the alpha bytes are 0, not opacity.
    BYTE  pal[32] = {};
    DWORD size = sizeof pal, type = 0;
    if (::RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Accent",
                       L"AccentPalette", RRF_RT_REG_BINARY, &type, pal, &size) == ERROR_SUCCESS &&
        size >= 28)
    {
        for (int i = 0; i < 7; ++i)
            t.accent_palette[i] = 0xFF000000u | (unsigned)pal[i * 4] | ((unsigned)pal[i * 4 + 1] << 8) |
                                  ((unsigned)pal[i * 4 + 2] << 16);
    }
    return t;
}

void set_title_bar_dark(HWND hwnd, bool dark)
{
    if (!hwnd)
        return;
    const BOOL on = dark ? TRUE : FALSE;
    // 20 is DWMWA_USE_IMMERSIVE_DARK_MODE from Windows 10 20H1; 19 before it.
    if (FAILED(::DwmSetWindowAttribute(hwnd, 20, &on, sizeof on)))
        ::DwmSetWindowAttribute(hwnd, 19, &on, sizeof on);
}

} // namespace win32
} // namespace desktop
} // namespace dil

#endif // _WIN32
