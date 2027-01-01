#include "dil/support/dil_desktop.h"
#include "dil/runtime/dil_ascii.h"

#include "dil/render/dil_draw.h"
#include "dil/render/dil_font.h"
#include "dil/runtime/dil_local_path.h"
#include "dil/runtime/dil_settings.h"
#include "dil/runtime/dil_text_edit.h"

#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#if defined(DIL_LINUX_DESKTOP)
#include "dil/support/linux/dil_desktop_linux.h"
#endif
#if defined(DIL_MACOS_DESKTOP)
#include "dil/support/macos/dil_desktop_cocoa.h"
#endif
#if defined(DIL_IOS_HOST)
#include "dil/support/ios/dil_view_uikit.h"
#endif

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <shellapi.h>
#ifdef _MSC_VER
#pragma comment(lib, "shell32.lib")   // ShellExecuteW, for Dil.openUrlExternally()
#pragma comment(lib, "advapi32.lib")  // RegOpenKeyExW, the installed fonts (registry_faces)
#endif
#endif

// fopen, deliberately: the _s variants MSVC suggests exist nowhere else, and
// this file is compiled by three different compilers.
#ifdef _MSC_VER
#pragma warning(disable : 4996)
#endif

namespace dil {
namespace desktop {
namespace {

// Theme.desktopScale: dp per 1/96 in on a real display (set_real_display).
float g_desktop_factor = 0.8f;

struct State
{
    Insets insets{};
    int    density = 160;
    float  px_per_inch = 160.0f;   // physical dots per inch, for Screen.pixelDensity
    float  zoom    = 1.0f;
    Rect   screen{};   // empty: the whole viewport
    float  font_scale = 1.0f;   // the phone's font-size setting, simulated
    bool   dark       = false;  // the phone's dark-mode setting, simulated
    bool   reduce_motion = false;   // the system's "reduce motion"
    unsigned accent   = 0;      // the system accent colour, 0 for none
    uint32_t accent_palette[7] = {};   // its shades, Light3..Dark3, 0 for none (uint32_t: not `unsigned` everywhere)
};

// Constant-initialisable, like dil_android.cpp's: no guard, no static constructor.
State g_state;

// Not constant-initialisable, so it is a function-local static rather than a
// global: nothing runs before main() to build it.
std::vector<std::string>& g_roots()
{
    static std::vector<std::string> roots;
    return roots;
}

} // namespace

void set_insets(int left, int top, int right, int bottom)
{
    g_state.insets = { left, top, right, bottom };
}

Insets insets()
{
    return g_state.insets;
}

void set_density(int dpi)
{
    g_state.density     = (dpi < 120 || dpi > 1280) ? 160 : dpi;
    g_state.px_per_inch = (float)g_state.density;
}

void set_desktop_factor(float f)
{
    g_desktop_factor = f < 0.25f ? 0.25f : f > 4.0f ? 4.0f : f;
}

float desktop_factor()
{
    return g_desktop_factor;
}

void set_real_display(int dpi)
{
    if (dpi < 48 || dpi > 768)
        dpi = 96;
    // dp = 1/96 in, times the desktop factor: the Material metrics (48 dp
    // buttons, 52x32 switches) are a phone's touch sizes, where 1 dp is 1/160
    // in, so a desktop draws them smaller. At 0.8, 96 dpi -> density 128,
    // 144 dpi -> 192. The style sets the factor (Theme.desktopScale).
    g_state.density     = (int)((float)dpi * 160.0f / 96.0f * g_desktop_factor + 0.5f);
    g_state.px_per_inch = (float)dpi;
    g_state.zoom        = 1.0f;
    g_state.insets      = Insets{};
}

int density()
{
    return g_state.density;
}

void set_zoom(float z)
{
    g_state.zoom = z > 0.0f ? z : 1.0f;
}

float zoom()
{
    return g_state.zoom;
}

float scale()
{
    return (float)g_state.density / 160.0f * g_state.zoom;
}

void set_screen(Rect window_rect)
{
    g_state.screen = window_rect;
}

Rect screen()
{
    if (g_state.screen.w > 0.0f && g_state.screen.h > 0.0f)
        return g_state.screen;

    return dil::display();
}

Rect safe_area()
{
    const Rect full = screen();

    // Edge to edge: the whole simulated display, as on the phone (see
    // dil::platform::set_edge_to_edge); the screen pads itself by Screen.safe*.
    if (dil::platform::edge_to_edge())
        return full;

    const float z = g_state.zoom;
    const float l = (float)g_state.insets.left   * z;
    const float t = (float)g_state.insets.top    * z;
    const float r = (float)g_state.insets.right  * z;
    const float b = (float)g_state.insets.bottom * z;

    const float w = full.w - l - r;
    const float h = full.h - t - b;
    if (w <= 0.0f || h <= 0.0f)
        return full;

    return Rect{ full.x + l, full.y + t, w, h };
}

//-----------------------------------------------------------------------------
// The platform, as a .dil reads it
//-----------------------------------------------------------------------------

namespace {

bool clipboard_read_hook(std::string& out)
{
    out = clipboard_text();
    return true;
}

void clipboard_write_hook(const char* text)
{
    set_clipboard_text(text);
}

bool open_url_hook(const char* url)
{
#if defined(_WIN32)
    const int n = ::MultiByteToWideChar(CP_UTF8, 0, url, -1, nullptr, 0);
    if (n <= 0)
        return false;
    std::wstring w((size_t)n, L'\0');
    ::MultiByteToWideChar(CP_UTF8, 0, url, -1, &w[0], n);
    // Anything above 32 is success, by ShellExecute's own old convention.
    return (INT_PTR)::ShellExecuteW(nullptr, L"open", w.c_str(), nullptr, nullptr, SW_SHOWNORMAL) > 32;
#elif defined(DIL_LINUX_DESKTOP)
    // The OpenURI portal when the D-Bus layer is up (stage L6); until then xdg-open, with no shell.
    return dil::desktop::lx::open_url(url);
#elif defined(DIL_MACOS_DESKTOP)
    // NSWorkspace.
    return dil::desktop::mac::open_url(url);
#elif defined(DIL_IOS_HOST)
    // UIApplication.
    return dil::desktop::ios::open_url(url);
#else
    (void)url;
    return false;
#endif
}

} // namespace

void set_font_scale(float s) { g_state.font_scale = s > 0.0f ? s : 1.0f; }
void set_dark(bool d)        { g_state.dark = d; }
void set_reduce_motion(bool r) { g_state.reduce_motion = r; }
void set_accent(unsigned c)  { g_state.accent = c; }
void set_accent_palette(const unsigned shades[7])
{
    for (int i = 0; i < 7; ++i)
        g_state.accent_palette[i] = shades[i];
}

void push_screen()
{
    // screen() is in window pixels and scale() folds the zoom in, so their
    // quotient is dp; an inset is in simulated device pixels, so it only
    // needs the density.
    const float s    = scale();
    const float dens = (float)g_state.density / 160.0f;
    const Rect  full = screen();
    dil::screen::set_size(full.w / s, full.h / s);
    dil::screen::set_insets((float)g_state.insets.left / dens, (float)g_state.insets.top / dens,
                            (float)g_state.insets.right / dens, (float)g_state.insets.bottom / dens);
    dil::screen::set_density(dens, g_state.px_per_inch / 25.4f);
    dil::screen::set_font_scale(g_state.font_scale);
    dil::screen::set_dark(g_state.dark);
    dil::screen::set_reduce_motion(g_state.reduce_motion);
    dil::screen::set_accent(g_state.accent);
    dil::screen::set_accent_palette(g_state.accent_palette);
}

void install_platform_hooks()
{
    dil::clipboard::set_hooks(&clipboard_read_hook, &clipboard_write_hook);
#if defined(DIL_IOS_HOST)
    dil::clipboard::set_has_text_hook(+[]() -> bool { return dil::desktop::ios::clipboard_has_text(); });
#endif
    dil::url::set_open_hook(&open_url_hook);

#if defined(_WIN32)
    // The user's short time format, for Dil.locale().timeFormat(): an 'H' in
    // it is the 24-hour clock, as Android's is24HourFormat() says for a phone.
    wchar_t fmt[80] = {};
    if (GetLocaleInfoEx(LOCALE_NAME_USER_DEFAULT, LOCALE_SSHORTTIME, fmt, 80) > 0)
        dil::platform::set_system_24_hour(wcschr(fmt, L'H') ? 1 : 0);
#endif
}

void set_lifecycle(app::State st)
{
    const app::State was = app::state();
    app::set_state(st);
    if (st == app::State::Active && was != app::State::Active)
        dil::clipboard::poll();
    if (st != app::State::Active)
        dil::settings::flush();
}

void open_settings(const std::string& path)
{
    dil::settings::open(path);
}

//-----------------------------------------------------------------------------
// System fonts
//-----------------------------------------------------------------------------

#if defined(_WIN32)

namespace {

std::string fonts_dir_system()
{
    wchar_t w[MAX_PATH] = {};
    if (!::GetWindowsDirectoryW(w, MAX_PATH))
        return "C:/Windows/Fonts";
    std::string out;
    const int n = ::WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
    if (n > 1)
    {
        out.resize((size_t)(n - 1));
        ::WideCharToMultiByte(CP_UTF8, 0, w, -1, &out[0], n, nullptr, nullptr);
    }
    return out + "/Fonts";
}

std::string fonts_dir_user()
{
    wchar_t w[MAX_PATH] = {};
    if (!::GetEnvironmentVariableW(L"LOCALAPPDATA", w, MAX_PATH))
        return std::string();
    std::string out;
    const int n = ::WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
    if (n > 1)
    {
        out.resize((size_t)(n - 1));
        ::WideCharToMultiByte(CP_UTF8, 0, w, -1, &out[0], n, nullptr, nullptr);
    }
    return out + "/Microsoft/Windows/Fonts";
}

bool font_exists(const std::string& p)
{
    // Wide: the per-user fonts folder is under a user name the code page may
    // not hold (review 2026-11-04d).
    const int    n = ::MultiByteToWideChar(CP_UTF8, 0, p.c_str(), -1, nullptr, 0);
    std::wstring w(n > 0 ? (size_t)n : 1, L' ');
    if (n > 0)
        ::MultiByteToWideChar(CP_UTF8, 0, p.c_str(), -1, &w[0], n);
    const DWORD a = ::GetFileAttributesW(w.c_str());
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

bool g_fluent_faces = false;

// The first of the files that has a glyph for `cp` (try_files() would hand back
// a symbol face that lacks the emoji, and stop there).
dil::font::Face* try_files_for(const char* const* names, int n, char32_t cp);

dil::font::Face* try_files(const char* const* names, int n)
{
    const std::string sys = fonts_dir_system();
    const std::string usr = fonts_dir_user();
    for (int i = 0; i < n; ++i)
    {
        std::string p = sys + "/" + names[i];
        if (font_exists(p))
            if (dil::font::Face* f = dil::font::load_file(p.c_str()))
                return f;
        if (!usr.empty())
        {
            p = usr + "/" + names[i];
            if (font_exists(p))
                if (dil::font::Face* f = dil::font::load_file(p.c_str()))
                    return f;
        }
    }
    return nullptr;
}

dil::font::Face* try_files_for(const char* const* names, int n, char32_t cp)
{
    for (int i = 0; i < n; ++i)
        if (dil::font::Face* f = try_files(&names[i], 1))
            if (dil::font::has_glyph(f, cp))
                return f;
    return nullptr;
}

// The fonts Windows lists (HKLM, then HKCU's per-user ones), each face with its
// family and style: "Calibri Bold Italic (TrueType)" = calibriz.ttf is
// Calibri, bold + italic. Only .ttf files (what try_files() loads too). Read
// once. The guess below ("<name>bd.ttf") found no bold of Calibri (calibrib),
// Verdana (verdanab) or a family named by its file ("georgia", "segoeui"), and
// select() thickened the regular glyphs instead.
struct RegFace
{
    std::string family;   // lower case, no spaces ("segoeui")
    std::string stem;     // the file's name without .ttf, lower case ("segoeuib")
    std::string file;     // a bare name in the Fonts folder, or a whole path (UTF-8)
    int         style = 0;   // 1 bold, 2 italic
};

std::string utf8_of(const wchar_t* w, int n)
{
    if (n <= 0)
        return std::string();
    const int    m = ::WideCharToMultiByte(CP_UTF8, 0, w, n, nullptr, 0, nullptr, nullptr);
    std::string  out(m > 0 ? (size_t)m : 0, '\0');
    if (m > 0)
        ::WideCharToMultiByte(CP_UTF8, 0, w, n, &out[0], m, nullptr, nullptr);
    return out;
}

std::string squeezed(const std::string& s)   // lower case, spaces out
{
    std::string out;
    for (char c : s)
        if (c != ' ')
            out += (char)dil::ascii::lower((unsigned char)c);
    return out;
}

const std::vector<RegFace>& registry_faces()
{
    static const std::vector<RegFace> faces = [] {
        std::vector<RegFace> out;
        for (HKEY root : { HKEY_LOCAL_MACHINE, HKEY_CURRENT_USER })
        {
            HKEY k = nullptr;
            if (::RegOpenKeyExW(root, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Fonts", 0, KEY_READ, &k) !=
                ERROR_SUCCESS)
                continue;
            for (DWORD i = 0;; ++i)
            {
                wchar_t    name[512];
                wchar_t    data[1024];
                DWORD      nn = 512, dn = sizeof data, type = 0;
                const LONG r  = ::RegEnumValueW(k, i, name, &nn, nullptr, &type, (BYTE*)data, &dn);
                if (r == ERROR_NO_MORE_ITEMS)
                    break;
                if (r != ERROR_SUCCESS || (type != REG_SZ && type != REG_EXPAND_SZ))
                    continue;
                data[dn / sizeof(wchar_t) < 1023 ? dn / sizeof(wchar_t) : 1023] = 0;
                const std::string file = utf8_of(data, (int)wcslen(data));
                if (file.size() <= 4 || squeezed(file.substr(file.size() - 4)) != ".ttf")
                    continue;
                size_t slash = file.find_last_of("\\/");
                slash        = slash == std::string::npos ? 0 : slash + 1;
                const std::string stem = squeezed(file.substr(slash, file.size() - 4 - slash));
                std::string       label = utf8_of(name, (int)nn);
                const size_t      paren = label.rfind(" (");
                if (paren != std::string::npos)
                    label.resize(paren);   // " (TrueType)"
                // Each of "A & B", its style words taken off the end.
                size_t from = 0;
                for (;;)
                {
                    const size_t amp  = label.find(" & ", from);
                    std::string  part = label.substr(from, amp == std::string::npos ? std::string::npos : amp - from);
                    std::string  low;
                    for (char c : part)
                        low += (char)dil::ascii::lower((unsigned char)c);
                    int style = 0;
                    for (;;)
                    {
                        static const struct { const char* word; int bit; } kWords[] = {
                            { " bold", 1 }, { " italic", 2 }, { " oblique", 2 }, { " regular", 0 },
                        };
                        bool cut = false;
                        for (const auto& w : kWords)
                        {
                            const size_t wn = strlen(w.word);
                            if (low.size() > wn && low.compare(low.size() - wn, wn, w.word) == 0)
                            {
                                low.resize(low.size() - wn);
                                style |= w.bit;
                                cut = true;
                            }
                        }
                        if (!cut)
                            break;
                    }
                    RegFace f;
                    f.family = squeezed(low);
                    f.stem   = stem;
                    f.file   = file;
                    f.style  = style;
                    if (!f.family.empty())
                        out.push_back(f);
                    if (amp == std::string::npos)
                        break;
                    from = amp + 3;
                }
            }
            ::RegCloseKey(k);
        }
        return out;
    }();
    return faces;
}

// `fam`'s own face for the style, as Windows lists it: by its family name in
// any case or spacing ("Calibri", "segoe ui"), or by its regular file's name
// ("georgia", "consola"). Null when Windows lists none: the guess goes on.
dil::font::Face* registry_face(const std::string& fam, bool bold, bool italic)
{
    const std::vector<RegFace>& faces = registry_faces();
    const std::string           key   = squeezed(fam);
    std::string                 family;
    for (const RegFace& f : faces)
        if (f.family == key)
        {
            family = key;
            break;
        }
    if (family.empty())
        for (const RegFace& f : faces)
            if (f.style == 0 && f.stem == key)
            {
                family = f.family;
                break;
            }
    if (family.empty())
        return nullptr;
    const int want = (bold ? 1 : 0) | (italic ? 2 : 0);
    for (const RegFace& f : faces)
    {
        if (f.family != family || f.style != want)
            continue;
        const bool whole = f.file.find(':') != std::string::npos || f.file.compare(0, 2, "\\\\") == 0;
        if (whole)
        {
            if (font_exists(f.file))
                if (dil::font::Face* face = dil::font::load_file(f.file.c_str()))
                    return face;
            continue;
        }
        const char* names[] = { f.file.c_str() };
        if (dil::font::Face* face = try_files(names, 1))
            return face;
    }
    return nullptr;
}

dil::font::Face* resolve_windows_face(const char* family, int weight, bool italic)
{
    if (!family || !*family)
        return nullptr;
    const std::string fam = family;
    const bool bold  = weight >= 600;
    const bool light = weight < 350;

    // The Fluent style's faces: Segoe UI Variable for the upright regular (its
    // default instance -- the font engine does not read variation axes), and
    // Segoe UI Semibold for Fluent's 600, which the classic set maps to bold.
    // Windows 10 has no Segoe UI Variable; the classic files stand in.
    if (g_fluent_faces && !italic &&
        (fam == "sans-serif" || fam == "sans" || fam == "system-ui" || fam == "Segoe UI Variable"))
    {
        if (weight >= 550 && weight < 650)
        {
            const char* names[] = { "seguisb.ttf", "segoeuib.ttf" };
            if (dil::font::Face* f = try_files(names, 2))
                return f;
        }
        else if (weight >= 350 && weight < 550)
        {
            const char* names[] = { "SegUIVar.ttf", "segoeui.ttf" };
            if (dil::font::Face* f = try_files(names, 2))
                return f;
        }
    }
    if (fam == "sans-serif" || fam == "sans" || fam == "Segoe UI" || fam == "system-ui" || fam == "Segoe UI Variable")
    {
        const char* one = italic ? (bold ? "segoeuiz.ttf" : "segoeuii.ttf")
                                 : bold ? "segoeuib.ttf" : light ? "segoeuil.ttf" : "segoeui.ttf";
        const char* names[] = { one, "segoeui.ttf", "arial.ttf" };
        return try_files(names, 3);
    }
    if (fam == "serif" || fam == "Georgia")
    {
        const char* one = italic ? (bold ? "georgiaz.ttf" : "georgiai.ttf") : bold ? "georgiab.ttf" : "georgia.ttf";
        const char* names[] = { one, "georgia.ttf", "times.ttf" };
        return try_files(names, 3);
    }
    if (fam == "monospace" || fam == "mono" || fam == "Consolas")
    {
        const char* one = italic ? (bold ? "consolaz.ttf" : "consolai.ttf") : bold ? "consolab.ttf" : "consola.ttf";
        const char* names[] = { one, "consola.ttf", "cour.ttf" };
        return try_files(names, 3);
    }

    // Any other family: its face for the style as Windows lists it, then by
    // the file names Windows gives the classic ones: "Arial" -> arial.ttf,
    // arialbd.ttf, ariali.ttf, arialbi.ttf. (A light weight has no face of
    // its own here: the regular.)
    if (dil::font::Face* f = registry_face(fam, bold, italic))
        return f;
    std::string low;
    for (char c : fam)
        if (c != ' ')
            low += (char)dil::ascii::lower((unsigned char)c);
    const std::string a = low + (bold ? (italic ? "bi" : "bd") : (italic ? "i" : "")) + ".ttf";
    const std::string b = low + ".ttf";
    const char* names[] = { a.c_str(), b.c_str() };
    return try_files(names, 2);
}

} // namespace

// A face for a code point no loaded face has: kana and ideographs from a CJK
// face, Hangul from Malgun, symbols and emoji from Segoe's. Loaded the first
// time one is asked for, so an app that never shows such text never reads them.
dil::font::Face* fallback_face(char32_t cp)
{
    const char* cjk[] = { "YuGothR.ttc", "msyh.ttc", "meiryo.ttc", "msgothic.ttc", "simsun.ttc" };
    const char* hangul[] = { "malgun.ttf" };
    const char* symbols[] = { "seguisym.ttf", "seguiemj.ttf" };
    if ((cp >= 0x1100 && cp <= 0x11FF) || (cp >= 0xAC00 && cp <= 0xD7AF) || (cp >= 0x3130 && cp <= 0x318F))
        return try_files(hangul, 1);
    // The whole CJK block run, as Android's table has it: radicals, Bopomofo, the enclosed
    // (U+3231) and compatibility (U+33A1) letters, the vertical forms. A plain
    // 0x3000-0x30FF / 0x3400-0x9FFF test left those with no face at all. Each face is
    // asked for the glyph, since YuGothic lacks Bopomofo and most of Extension B.
    if ((cp >= 0x2E80 && cp <= 0x9FFF) || (cp >= 0xF900 && cp <= 0xFAFF) || (cp >= 0xFE30 && cp <= 0xFE4F) ||
        (cp >= 0xFF00 && cp <= 0xFFEF) || (cp >= 0x20000 && cp <= 0x2FFFF))
        return try_files_for(cjk, 5, cp);
    if ((cp >= 0x2190 && cp <= 0x2BFF) || (cp >= 0x1F000 && cp <= 0x1FAFF))
    {
        // Emoji first for the pictograph planes, text symbols first for arrows and the like.
        const char* emoji_first[] = { "seguiemj.ttf", "seguisym.ttf" };
        return cp >= 0x1F000 ? try_files_for(emoji_first, 2, cp) : try_files_for(symbols, 2, cp);
    }

    // The scripts that need the complex-text path (TEXT bidi, shaping) and a face
    // with them: Windows ships one for each.
    const char* arabic[]  = { "segoeui.ttf", "tahoma.ttf", "arial.ttf" };
    const char* indic[]   = { "Nirmala.ttc" };
    const char* sea[]     = { "LeelawUI.ttf", "leelawui.ttf", "tahoma.ttf", "Nirmala.ttc" };
    const char* tibetan[] = { "himalaya.ttf" };
    const char* myanmar[] = { "mmrtext.ttf" };
    const char* ethiopic[] = { "nyala.ttf" };
    const char* mongol[]  = { "monbaiti.ttf" };
    const char* general[] = { "segoeui.ttf", "seguisym.ttf", "arial.ttf" };
    if ((cp >= 0x0590 && cp <= 0x08FF) || (cp >= 0xFB1D && cp <= 0xFDFF) || (cp >= 0xFE70 && cp <= 0xFEFF) ||
        (cp >= 0x1EE00 && cp <= 0x1EEFF))
        return try_files(arabic, 3);                       // Hebrew, Arabic, Syriac, Thaana, N'Ko
    if ((cp >= 0x0900 && cp <= 0x0DFF) || (cp >= 0xA8E0 && cp <= 0xA8FF) || (cp >= 0x11000 && cp <= 0x111FF))
        return try_files(indic, 1);
    if ((cp >= 0x0E00 && cp <= 0x0EFF) || (cp >= 0x1780 && cp <= 0x17FF) || (cp >= 0x19E0 && cp <= 0x19FF))
        return try_files(sea, 4);
    if (cp >= 0x0F00 && cp <= 0x0FFF)
        return try_files(tibetan, 1);
    if (cp >= 0x1000 && cp <= 0x109F)
        return try_files(myanmar, 1);
    if ((cp >= 0x1200 && cp <= 0x139F) || (cp >= 0x2D80 && cp <= 0x2DDF))
        return try_files(ethiopic, 1);
    if (cp >= 0x1800 && cp <= 0x18AF)
        return try_files(mongol, 1);
    if (cp >= 0x0300 && cp <= 0x2BFF)
        return try_files(general, 3);                      // combining marks, Georgian, Armenian, symbols
    return nullptr;
}

void use_fluent_faces(bool on) { g_fluent_faces = on; }

void use_system_fallback_fonts() { dil::font::set_fallback_loader(&fallback_face); }

bool use_system_fonts(float default_px)
{
    dil::font::set_fallback_loader(&fallback_face);
    dil::font::Face* def = resolve_windows_face("sans-serif", 400, false);
    dil::font::set_default(def, default_px);
    dil::font::set_default_family("sans-serif");
    dil::font::set_resolver(&resolve_windows_face);
    if (def)
        dil::font::register_face("sans-serif", dil::font::WeightNormal, false, def);
    return def != nullptr;
}

#elif !defined(DIL_LINUX_DESKTOP) && !defined(DIL_MACOS_DESKTOP) && !defined(DIL_IOS_HOST)

bool use_system_fonts(float) { return false; }
void use_system_fallback_fonts() {}
void use_fluent_faces(bool) {}

#endif   // Linux: dil/support/linux/dil_fonts_linux.cpp; the Mac: dil/support/macos/dil_fonts_macos.mm

void add_asset_root(const std::string& dir)
{
    for (const std::string& d : g_roots())
        if (d == dir)
            return;
    g_roots().push_back(dir);
}

const std::vector<std::string>& asset_roots()
{
    return g_roots();
}

namespace {

const uint8_t* g_pak      = nullptr;
size_t         g_pak_size = 0;

uint32_t rd32(const uint8_t* p) { return p[0] | (p[1] << 8) | (p[2] << 16) | ((uint32_t)p[3] << 24); }
uint32_t rd16(const uint8_t* p) { return p[0] | (p[1] << 8); }

// The entry called `path` in the embedded pak (dil_pack.cpp's format), or false.
bool pak_find(const char* path, const uint8_t** data, size_t* size)
{
    if (!g_pak || g_pak_size < 12 || memcmp(g_pak, "DILP", 4) != 0)
        return false;
    const uint32_t count = rd32(g_pak + 8);
    const size_t   want  = strlen(path);
    const uint8_t* p     = g_pak + 12;
    const uint8_t* end   = g_pak + g_pak_size;
    for (uint32_t i = 0; i < count && p + 2 <= end; ++i)
    {
        const size_t len = rd16(p);
        if (p + 2 + len + 8 > end)
            return false;
        const uint32_t off = rd32(p + 2 + len);
        const uint32_t sz  = rd32(p + 2 + len + 4);
        if (len == want && memcmp(p + 2, path, len) == 0)
        {
            if ((size_t)off + sz > g_pak_size)
                return false;
            *data = g_pak + off;
            *size = sz;
            return true;
        }
        p += 2 + len + 8;
    }
    return false;
}

} // namespace

bool pak_lookup(const char* path, const uint8_t** data, size_t* size)
{
    return pak_find(path, data, size);
}

void set_embedded_assets(const void* data, size_t size)
{
    g_pak      = (const uint8_t*)data;
    g_pak_size = size;
}

} // namespace desktop

//-----------------------------------------------------------------------------
// Assets
//-----------------------------------------------------------------------------
//
// The desktop counterpart of the APK's assets: a source is looked for under
// each root that was added, in the order they were added. The preview adds the
// directory of every .dil it was given, which is where images sit relative to
// the file that names them -- so the same string finds the same picture here
// and on the phone.
//
// Declared in dil/runtime/dil.h and called only from dil_image.cpp.
bool read_asset(const char* path, std::vector<uint8_t>& out)
{
    out.clear();
    {
        const uint8_t* d = nullptr;
        size_t         n = 0;
        if (desktop::pak_lookup(path, &d, &n))
        {
            out.assign(d, d + n);
            return !out.empty();
        }
    }
    for (const std::string& root : desktop::asset_roots())
    {
        const std::string full = root + "/" + path;
        // UTF-8 on Windows too: the .dil's directory -- an asset root -- may be
        // under a user name the code page cannot spell (review 2026-11-05b).
        FILE* f = dil::open_local(full, "rb");
        if (!f)
            continue;

        fseek(f, 0, SEEK_END);
        const long size = ftell(f);
        fseek(f, 0, SEEK_SET);
        if (size > 0)
        {
            out.resize((size_t)size);
            if (fread(out.data(), 1, out.size(), f) != out.size())
                out.clear();
        }
        fclose(f);
        if (!out.empty())
            return true;
    }
    return false;
}

// read_asset() into memory that is never freed: the desktop has no APK to map,
// and what asks for this -- a bundled font -- keeps its bytes for good.
bool map_asset(const char* path, const void** data, size_t* size)
{
    *data = nullptr;
    *size = 0;
    {
        const uint8_t* d = nullptr;
        size_t         n = 0;
        if (desktop::pak_lookup(path, &d, &n) && n)
        {
            *data = d;
            *size = n;
            return true;
        }
    }
    std::vector<uint8_t> bytes;
    if (!read_asset(path, bytes) || bytes.empty())
        return false;
    std::vector<uint8_t>* kept = new std::vector<uint8_t>(std::move(bytes));
    *data = kept->data();
    *size = kept->size();
    return true;
}

//-----------------------------------------------------------------------------
// Clipboard
//-----------------------------------------------------------------------------

#if defined(_WIN32)

// The platform's clipboard rather than a toolkit's: dil_support has to work
// whether or not the host happens to link one.
// The clipboard may be open in another program this instant (a clipboard
// manager, a remote desktop, the app that just copied): a few tries, as
// dil_clipboard_win32.cpp's, so a paste right after a copy elsewhere is not
// an empty one.
bool open_clipboard(HWND owner)
{
    for (int i = 0; i < 10; ++i)
    {
        if (::OpenClipboard(owner))
            return true;
        ::Sleep(10);
    }
    return false;
}

std::string clipboard_text()
{
    if (!open_clipboard(nullptr))
        return std::string();

    std::string out;
    if (HANDLE h = ::GetClipboardData(CF_UNICODETEXT))
    {
        if (const wchar_t* w = (const wchar_t*)::GlobalLock(h))
        {
            // Up to the nul, but never past the block: another program's
            // text need not end in one.
            const size_t most = ::GlobalSize(h) / sizeof(wchar_t);
            size_t len = 0;
            while (len < most && w[len])
                ++len;
            const int wn = len > (size_t)INT_MAX ? INT_MAX : (int)len;
            const int n = wn ? ::WideCharToMultiByte(CP_UTF8, 0, w, wn, nullptr, 0, nullptr, nullptr) : 0;
            if (n > 0)
            {
                out.resize((size_t)n);
                ::WideCharToMultiByte(CP_UTF8, 0, w, wn, &out[0], n, nullptr, nullptr);
            }
            ::GlobalUnlock(h);
        }
    }
    ::CloseClipboard();
    return out;
}

void set_clipboard_text(const std::string& text)
{
    const int n = ::MultiByteToWideChar(CP_UTF8, 0, text.c_str(), (int)text.size(), nullptr, 0);
    HGLOBAL h = ::GlobalAlloc(GMEM_MOVEABLE, (SIZE_T)(n + 1) * sizeof(wchar_t));
    if (!h)
        return;
    if (wchar_t* w = (wchar_t*)::GlobalLock(h))
    {
        ::MultiByteToWideChar(CP_UTF8, 0, text.c_str(), (int)text.size(), w, n);
        w[n] = 0;
        ::GlobalUnlock(h);
    }
    // An owner window, not null: opened with none, EmptyClipboard() leaves the
    // clipboard ownerless, and EmptyClipboard's documentation says
    // SetClipboardData() then fails. A message-only window of our own.
    static HWND owner = ::CreateWindowExW(0, L"STATIC", L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr,
                                          ::GetModuleHandleW(nullptr), nullptr);
    if (open_clipboard(owner))
    {
        ::EmptyClipboard();
        if (!::SetClipboardData(CF_UNICODETEXT, h))
            ::GlobalFree(h);
        ::CloseClipboard();
    }
    else
    {
        ::GlobalFree(h);
    }
}

#elif defined(DIL_LINUX_DESKTOP)

// The window system's: the Wayland data device or the X11 selection, through the host's Display.
std::string clipboard_text()                       { return dil::desktop::lx::clipboard_get(); }
void        set_clipboard_text(const std::string& t) { dil::desktop::lx::clipboard_set(t); }

#elif defined(DIL_MACOS_DESKTOP)

// NSPasteboard.
std::string clipboard_text()                       { return dil::desktop::mac::clipboard_get(); }
void        set_clipboard_text(const std::string& t) { dil::desktop::mac::clipboard_set(t); }

#elif defined(DIL_IOS_HOST)

// UIPasteboard.
std::string clipboard_text()                       { return dil::desktop::ios::clipboard_get(); }
void        set_clipboard_text(const std::string& t) { dil::desktop::ios::clipboard_set(t); }

#else

// Nothing to talk to on a bare desktop build; the editors simply copy nothing.
std::string clipboard_text()                      { return std::string(); }
void        set_clipboard_text(const std::string&) {}

#endif

//-----------------------------------------------------------------------------
// Input method
//-----------------------------------------------------------------------------

// The host's, if it has an input method (dil_desktop_win32.cpp); otherwise the
// preview's way: the computer's keyboard, as key events.
namespace desktop {
namespace {
ImeHooks g_ime;
}
void set_ime_hooks(const ImeHooks& hooks) { g_ime = hooks; }
} // namespace desktop

//-----------------------------------------------------------------------------
// What a frame drew, as one number
//-----------------------------------------------------------------------------

namespace desktop {
namespace {

struct Fnv
{
    uint64_t h;

    template <class T>
    void add(const T& v)
    {
        const unsigned char* p = reinterpret_cast<const unsigned char*>(&v);
        for (size_t i = 0; i < sizeof v; ++i)
        {
            h ^= p[i];
            h *= 1099511628211ull;
        }
    }
    void bytes(const void* data, size_t n)
    {
        const unsigned char* p = static_cast<const unsigned char*>(data);
        for (size_t i = 0; i < n; ++i)
        {
            h ^= p[i];
            h *= 1099511628211ull;
        }
    }
};

} // namespace

uint64_t hash_draw_list(uint64_t seed, const DrawList& dl)
{
    // A field added to DrawCmd has to be added below, or a frame that changes only
    // it is taken for one that drew nothing new. (Pointers are 8 bytes wide here and
    // on every host that has Window elements.)
    static_assert(sizeof(void*) != 8 || sizeof(DrawCmd) == 96, "DrawCmd changed: hash_draw_list() hashes its fields one by one");

    Fnv f{ seed };
    f.bytes(dl.vertices().data(), dl.vertices().size() * sizeof(dl.vertices()[0]));
    f.bytes(dl.indices().data(), dl.indices().size() * sizeof(dl.indices()[0]));
    for (const DrawCmd& c : dl.commands())
    {
        f.add(c.clip.x0);
        f.add(c.clip.y0);
        f.add(c.clip.x1);
        f.add(c.clip.y1);
        f.add(c.tex);
        f.add(c.idx_offset);
        f.add(c.elem_count);
        f.add(c.pass);
        f.add(c.tex_pass);
        f.add(c.effect.kind);
        f.add(c.effect.radius);
        f.add(c.effect.offset_x);
        f.add(c.effect.offset_y);
        f.add(c.effect.color);
        f.add(c.effect.amount);
        f.add(c.effect.program);
        f.add(c.effect.custom);
        f.add(c.variant);
        f.add(c.vparams);
        f.add(c.sampler);
        f.add(c.blend);
        f.add(c.tex1);
        f.add(c.stencil);
#ifdef DIL_SOFT
        f.add(c.kind);
        f.add(c.uvmap);
#endif
    }
#ifdef DIL_SOFT
    // The software renderer's list holds items for most of what is drawn (dil_draw.h, "Items"): rectangles
    // and quads have no padding and go in whole, a shape field by field.
    f.bytes(dl.item_rects().data(), dl.item_rects().size() * sizeof(ItemRect));
    f.bytes(dl.item_quads().data(), dl.item_quads().size() * sizeof(ItemQuad));
    f.bytes(dl.item_points().data(), dl.item_points().size() * sizeof(Vec2));
    for (const ItemShape& s : dl.item_shapes())
    {
        f.add(s.kind);
        f.add(s.even_odd);
        f.add(s.brush);
        f.add(s.col);
        f.add(s.x0);
        f.add(s.y0);
        f.add(s.x1);
        f.add(s.y1);
        f.bytes(s.r, sizeof s.r);
        f.add(s.border);
        f.add(s.border_col);
        f.add(s.first);
        f.add(s.count);
    }
    for (const ItemBrush& b : dl.item_brushes())
    {
        f.add(b.tx);
        f.add(b.ty);
        f.add(b.t0);
        f.add(b.first);
        f.add(b.count);
    }
    for (const GradientStop& g : dl.item_stops())
    {
        f.add(g.at);
        f.add(g.col);
    }
    f.bytes(dl.item_uvmaps().data(), dl.item_uvmaps().size() * sizeof(Mat2D));
#endif
    return f.h;
}
} // namespace desktop

void ime_show(TextInput& e) { if (desktop::g_ime.show) desktop::g_ime.show(e); }
void ime_hide(TextInput& e) { if (desktop::g_ime.hide) desktop::g_ime.hide(e); }
void ime_update(TextInput& e, bool restart) { if (desktop::g_ime.update) desktop::g_ime.update(e, restart); }
void ime_poll(TextInput& e) { if (desktop::g_ime.poll) desktop::g_ime.poll(e); }

} // namespace dil
