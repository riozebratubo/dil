// DIL - the simulator board: a desktop window standing in for a panel.
// See dil_embedded.h.
//
// What an embedded app is written and looked at with, on the PC: the same
// host, the same software renderer and the same pixel format as the device,
// with the panel's memory kept here and shown in a window. It is the device's
// limits that make it worth having, so it keeps them:
//
//   --panel 320x240     the panel, in pixels (480x320 by default)
//   --dpi 160           what a dp is on it
//   --format 565|8888   RGB565 (the default) or BGRX8888
//   --bands N           no framebuffer: frames go out N rows at a time, as to
//                       a panel on a bus (the default, 20 rows). --bands 0 is
//                       a board with a framebuffer.
//   --budget BYTES      how much the layers of a frame may take; 0 for no limit
//   --zoom Z            window pixels a panel pixel (2 by default)
//   --mouse             the pointer is a mouse (it hovers); by default it is a
//                       finger on a touch panel
//
// and for a check without anyone watching:
//
//   --click X,Y         a tap there (panel pixels), a few frames in; repeatable
//   --shot FILE.bmp     the panel written there once it is at rest, and the app ends
//   --hidden            no window shown
//
// As it ends it says what the device would have needed: the frames drawn, the
// bytes sent to the panel, the band buffer's size and the most the layers took.
//
// Windows only; a Linux desktop gets the same from dil_board_linuxfb.cpp's
// fbdev path under a virtual framebuffer.

#if defined(_WIN32)

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "dil/embedded/dil_embedded.h"
#include "dil/render/dil_font.h"
#include "dil/runtime/dil_keycodes.h"
#include "dil/runtime/dil_log.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <deque>
#include <string>
#include <utility>
#include <vector>

namespace {

using dil::embedded::Display;
using dil::embedded::Event;

struct Options
{
    int    w = 480, h = 320, dpi = 160;
    bool   rgb565 = true;
    int    bands  = 20;
    size_t budget = 0;
    int    zoom   = 2;
    int    rotate = 0;
    bool   mouse  = false;
    bool   hidden = false;
    std::string                      shot;
    std::string                      bake;
    std::vector<std::pair<int, int>> clicks;
};

Options              g_opt;
HWND                 g_hwnd = nullptr;
std::vector<uint8_t> g_panel;       // what the panel shows, in its own format
std::vector<uint32_t> g_dib;        // ...as the window draws it
std::deque<Event>    g_events;
bool                 g_down = false;
LARGE_INTEGER        g_freq, g_start;

// What the device would have needed.
long long g_frames = 0, g_shown = 0, g_sent_bytes = 0;
size_t    g_band_bytes = 0, g_layer_peak = 0;
double    g_last_change = 0.0;
int       g_quiet_frames = 0;

double now_seconds()
{
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return (double)(t.QuadPart - g_start.QuadPart) / (double)g_freq.QuadPart;
}

int bpp() { return g_opt.rgb565 ? 2 : 4; }

void parse(int argc, char** argv)
{
    for (int i = 1; i < argc; ++i)
    {
        const std::string a = argv[i];
        const char*       v = i + 1 < argc ? argv[i + 1] : nullptr;
        if (a == "--panel" && v)
        {
            sscanf(v, "%dx%d", &g_opt.w, &g_opt.h);
            ++i;
        }
        else if (a == "--dpi" && v)
            g_opt.dpi = atoi(argv[++i]);
        else if (a == "--format" && v)
            g_opt.rgb565 = strcmp(argv[++i], "8888") != 0;
        else if (a == "--bands" && v)
            g_opt.bands = atoi(argv[++i]);
        else if (a == "--budget" && v)
            g_opt.budget = (size_t)strtoull(argv[++i], nullptr, 10);
        else if (a == "--zoom" && v)
            g_opt.zoom = atoi(argv[++i]);
        else if (a == "--rotate" && v)
            g_opt.rotate = atoi(argv[++i]);
        else if (a == "--mouse")
            g_opt.mouse = true;
        else if (a == "--hidden")
            g_opt.hidden = true;
        else if (a == "--bake-glyphs" && v)
            g_opt.bake = argv[++i];
        else if (a == "--shot" && v)
            g_opt.shot = argv[++i];
        else if (a == "--click" && v)
        {
            int x = 0, y = 0;
            if (sscanf(argv[++i], "%d,%d", &x, &y) == 2)
                g_opt.clicks.push_back({ x, y });
        }
    }
    if (g_opt.w < 16 || g_opt.h < 16 || g_opt.w > 4096 || g_opt.h > 4096)
    {
        g_opt.w = 480;
        g_opt.h = 320;
    }
    g_opt.zoom = g_opt.zoom < 1 ? 1 : (g_opt.zoom > 8 ? 8 : g_opt.zoom);
}

// The panel's memory as the 32-bit rows a window draws.
void panel_to_dib(int y0, int y1)
{
    const int w = g_opt.w;
    for (int y = y0; y < y1; ++y)
    {
        uint32_t* out = g_dib.data() + (size_t)y * (size_t)w;
        if (g_opt.rgb565)
        {
            const uint16_t* in = (const uint16_t*)(const void*)(g_panel.data() + (size_t)y * (size_t)w * 2);
            for (int x = 0; x < w; ++x)
            {
                const uint32_t r = (in[x] >> 11) & 31u, g = (in[x] >> 5) & 63u, b = in[x] & 31u;
                out[x] = (((r << 3) | (r >> 2)) << 16) | (((g << 2) | (g >> 4)) << 8) | ((b << 3) | (b >> 2));
            }
        }
        else
            memcpy(out, g_panel.data() + (size_t)y * (size_t)w * 4, (size_t)w * 4);
    }
}

void push_pointer(Event::Kind kind, LPARAM lp)
{
    Event e;
    e.kind  = kind;
    e.mouse = g_opt.mouse;
    e.x     = (float)(short)LOWORD(lp) / (float)g_opt.zoom;
    e.y     = (float)(short)HIWORD(lp) / (float)g_opt.zoom;
    g_events.push_back(e);
}

int key_of(WPARAM vk)
{
    using namespace dil::keys;
    switch (vk)
    {
    case VK_ESCAPE: return Key_Back;   // the device's Back
    case VK_TAB:    return Key_Tab;
    case VK_BACK:   return Key_Backspace;
    case VK_RETURN: return Key_Return;
    case VK_DELETE: return Key_Delete;
    case VK_HOME:   return Key_Home;
    case VK_END:    return Key_End;
    case VK_LEFT:   return Key_Left;
    case VK_UP:     return Key_Up;
    case VK_RIGHT:  return Key_Right;
    case VK_DOWN:   return Key_Down;
    default:        return 0;
    }
}

int mods_now()
{
    using namespace dil::keys;
    return (GetKeyState(VK_SHIFT) < 0 ? ShiftModifier : 0) | (GetKeyState(VK_CONTROL) < 0 ? ControlModifier : 0) |
           (GetKeyState(VK_MENU) < 0 ? AltModifier : 0);
}

LRESULT CALLBACK wnd_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    switch (m)
    {
    case WM_LBUTTONDOWN:
        g_down = true;
        SetCapture(h);
        push_pointer(Event::Down, lp);
        return 0;
    case WM_MOUSEMOVE:
        if (g_down || g_opt.mouse)
            push_pointer(Event::Move, lp);
        return 0;
    case WM_LBUTTONUP:
        if (g_down)
        {
            g_down = false;
            ReleaseCapture();
            push_pointer(Event::Up, lp);
        }
        return 0;
    case WM_MOUSEWHEEL:
    {
        POINT p = { (short)LOWORD(lp), (short)HIWORD(lp) };
        ScreenToClient(h, &p);
        Event e;
        e.kind  = Event::Wheel;
        e.x     = (float)p.x / (float)g_opt.zoom;
        e.y     = (float)p.y / (float)g_opt.zoom;
        e.wheel = (float)(short)HIWORD(wp) / 120.0f;
        g_events.push_back(e);
        return 0;
    }
    case WM_KEYDOWN:
    case WM_KEYUP:
        if (const int k = key_of(wp))
        {
            Event e;
            e.kind   = m == WM_KEYDOWN ? Event::KeyDown : Event::KeyUp;
            e.key    = k;
            e.mods   = mods_now();
            e.repeat = m == WM_KEYDOWN && (lp & (1 << 30)) != 0;
            g_events.push_back(e);
        }
        return 0;
    case WM_CHAR:
        if (wp >= 32 && wp != 127)
        {
            Event   e;
            wchar_t w[2] = { (wchar_t)wp, 0 };
            WideCharToMultiByte(CP_UTF8, 0, w, 1, e.text, (int)sizeof e.text - 1, nullptr, nullptr);
            e.kind = Event::KeyDown;
            e.key  = wp < 128 ? (int)(wp >= 'a' && wp <= 'z' ? wp - 32 : wp) : 0;
            e.mods = mods_now();
            g_events.push_back(e);
            e.kind = Event::KeyUp;
            e.text[0] = 0;
            g_events.push_back(e);
        }
        return 0;
    case WM_PAINT:
    {
        PAINTSTRUCT ps;
        HDC         dc = BeginPaint(h, &ps);
        panel_to_dib(0, g_opt.h);
        BITMAPINFO bi;
        memset(&bi, 0, sizeof bi);
        bi.bmiHeader.biSize        = sizeof bi.bmiHeader;
        bi.bmiHeader.biWidth       = g_opt.w;
        bi.bmiHeader.biHeight      = -g_opt.h;
        bi.bmiHeader.biPlanes      = 1;
        bi.bmiHeader.biBitCount    = 32;
        bi.bmiHeader.biCompression = BI_RGB;
        SetStretchBltMode(dc, COLORONCOLOR);
        StretchDIBits(dc, 0, 0, g_opt.w * g_opt.zoom, g_opt.h * g_opt.zoom, 0, 0, g_opt.w, g_opt.h, g_dib.data(), &bi,
                      DIB_RGB_COLORS, SRCCOPY);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_ERASEBKGND:
        return 1;
    case WM_CLOSE:
    {
        Event e;
        e.kind = Event::Quit;
        g_events.push_back(e);
        return 0;
    }
    default:
        break;
    }
    return DefWindowProcW(h, m, wp, lp);
}

bool write_shot(const std::string& path)
{
    panel_to_dib(0, g_opt.h);
    FILE* f = fopen(path.c_str(), "wb");
    if (!f)
        return false;
    const int        w = g_opt.w, h = g_opt.h;
    BITMAPFILEHEADER fh;
    BITMAPINFOHEADER ih;
    memset(&fh, 0, sizeof fh);
    memset(&ih, 0, sizeof ih);
    fh.bfType     = 0x4D42;
    fh.bfOffBits  = sizeof fh + sizeof ih;
    fh.bfSize     = fh.bfOffBits + (DWORD)w * (DWORD)h * 4;
    ih.biSize     = sizeof ih;
    ih.biWidth    = w;
    ih.biHeight   = -h;
    ih.biPlanes   = 1;
    ih.biBitCount = 32;
    fwrite(&fh, sizeof fh, 1, f);
    fwrite(&ih, sizeof ih, 1, f);
    fwrite(g_dib.data(), 4, (size_t)w * (size_t)h, f);
    fclose(f);
    return true;
}

//-- the board -----------------------------------------------------------------

bool board_begin(Display& d)
{
    g_panel.assign((size_t)g_opt.w * (size_t)g_opt.h * (size_t)bpp(), 0);
    g_dib.assign((size_t)g_opt.w * (size_t)g_opt.h, 0);

    WNDCLASSEXW wc;
    memset(&wc, 0, sizeof wc);
    wc.cbSize        = sizeof wc;
    wc.lpfnWndProc   = &wnd_proc;
    wc.hInstance     = GetModuleHandleW(nullptr);
    wc.hCursor       = LoadCursorW(nullptr, (LPCWSTR)IDC_ARROW);
    wc.lpszClassName = L"DilPanelSim";
    RegisterClassExW(&wc);
    RECT        r     = { 0, 0, g_opt.w * g_opt.zoom, g_opt.h * g_opt.zoom };
    const DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
    AdjustWindowRect(&r, style, FALSE);
    wchar_t title[96];
    swprintf(title, 96, L"DIL panel %d x %d, %ls%ls", g_opt.w, g_opt.h, g_opt.rgb565 ? L"RGB565" : L"BGRX8888",
             g_opt.bands > 0 ? L", in bands" : L"");
    g_hwnd = CreateWindowExW(0, wc.lpszClassName, title, style, CW_USEDEFAULT, CW_USEDEFAULT, r.right - r.left,
                             r.bottom - r.top, nullptr, nullptr, wc.hInstance, nullptr);
    if (!g_hwnd)
    {
        dil::log_error("dil", "the simulator's window could not be made");
        return false;
    }
    if (!g_opt.hidden)
        ShowWindow(g_hwnd, SW_SHOWNORMAL);

    d.width        = g_opt.w;
    d.height       = g_opt.h;
    d.dpi          = g_opt.dpi;
    d.format       = g_opt.rgb565 ? dil::soft::PixelFormat::RGB565 : dil::soft::PixelFormat::BGRX8888;
    d.layer_budget = g_opt.budget;
    if (!g_opt.bake.empty())
        dil::embedded::ignore_glyphs();   // made again, from nothing
    d.rotation     = g_opt.rotate;
    if (g_opt.bands > 0)
    {
        d.pixels    = nullptr;
        d.band_rows = g_opt.bands;
        g_band_bytes = (size_t)g_opt.w * (size_t)g_opt.bands * (size_t)bpp();
    }
    else
    {
        d.pixels     = g_panel.data();
        d.stride     = g_opt.w * bpp();
        d.buffer_age = 1;
    }
    return true;
}

void board_flush(int x, int y, int w, int h, const void* pixels)
{
    if (x < 0 || y < 0 || w <= 0 || h <= 0 || x + w > g_opt.w || y + h > g_opt.h)
        return;
    const int b = bpp();
    for (int row = 0; row < h; ++row)
        memcpy(g_panel.data() + ((size_t)(y + row) * (size_t)g_opt.w + (size_t)x) * (size_t)b,
               (const uint8_t*)pixels + (size_t)row * (size_t)w * (size_t)b, (size_t)w * (size_t)b);
    g_sent_bytes += (long long)w * h * b;
}

void board_frame_end(int x, int y, int w, int h)
{
    ++g_frames;
    const size_t peak = dil::soft::layer_peak();
    g_layer_peak = peak > g_layer_peak ? peak : g_layer_peak;
    if (w <= 0 || h <= 0)
    {
        ++g_quiet_frames;
        return;
    }
    g_quiet_frames = 0;
    ++g_shown;
    g_last_change = now_seconds();
    if (g_opt.bands <= 0)
        g_sent_bytes += (long long)w * h * bpp();   // what a board that copies the changed part would move
    RECT r = { x * g_opt.zoom, y * g_opt.zoom, (x + w) * g_opt.zoom, (y + h) * g_opt.zoom };
    InvalidateRect(g_hwnd, &r, FALSE);
    UpdateWindow(g_hwnd);
}

bool board_poll(Event& e)
{
    MSG msg;
    while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE))
    {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    // The scripted taps, by the clock (an app at rest draws no frame to count):
    // the first a quarter of a second in, a press and its release a tenth apart.
    static double next_click = 0.25;
    static int    phase      = 0;
    if (!g_opt.clicks.empty() && g_shown > 0 && now_seconds() >= next_click)
    {
        Event c;
        c.kind  = phase == 0 ? Event::Down : Event::Up;
        c.mouse = g_opt.mouse;
        c.x    = (float)g_opt.clicks.front().first;
        c.y    = (float)g_opt.clicks.front().second;
        if (g_opt.mouse && phase == 0)
        {
            // a mouse gets there before it presses
            Event m = c;
            m.kind  = Event::Move;
            g_events.push_back(m);
        }
        g_events.push_back(c);
        if (phase == 1)
            g_opt.clicks.erase(g_opt.clicks.begin());
        phase         = 1 - phase;
        next_click    = now_seconds() + 0.1;
        g_last_change = now_seconds();   // the picture waits for what the tap does
    }
    // The picture, once nothing has changed for half a second.
    if (!g_opt.shot.empty() && g_opt.clicks.empty() && g_shown > 0 && now_seconds() - g_last_change > 0.5)
    {
        if (!write_shot(g_opt.shot))
            dil::log_error("dil", "%s could not be written", g_opt.shot.c_str());
        g_opt.shot.clear();
        Event q;
        q.kind = Event::Quit;
        g_events.push_back(q);
    }
    if (g_events.empty())
        return false;
    e = g_events.front();
    g_events.pop_front();
    return true;
}

void board_wait(double seconds)
{
    // A scripted run looks again soon: its taps and its picture go by frames and by the clock.
    if ((!g_opt.clicks.empty() || !g_opt.shot.empty()) && (seconds < 0.0 || seconds > 0.05))
        seconds = 0.05;
    const DWORD ms = seconds < 0.0 ? INFINITE : (DWORD)(seconds * 1000.0 + 0.999);
    MsgWaitForMultipleObjects(0, nullptr, FALSE, ms, QS_ALLINPUT);
}

void board_wake()
{
    if (g_hwnd)
        PostMessageW(g_hwnd, WM_NULL, 0, 0);
}

void board_end()
{
    printf("panel %d x %d %s: %lld frames built, %lld shown; %lld bytes to the panel", g_opt.w, g_opt.h,
           g_opt.rgb565 ? "RGB565" : "BGRX8888", g_frames, g_shown, g_sent_bytes);
    if (g_opt.bands > 0)
        printf("; band buffer %zu bytes (%d rows)", g_band_bytes, g_opt.bands);
    else
        printf("; framebuffer %zu bytes", g_panel.size());
    printf("; layers %zu bytes at most", g_layer_peak);
    {
        // (a page adopted from the program is in the device's flash, not its memory)
        const dil::font::AtlasStats a = dil::font::atlas_stats();
        const int                   in_memory = a.pages - dil::font::baked_pages();
        printf("; glyph atlas %d page(s) of %d x %d (%zu bytes of memory, %d page(s) baked), %d glyphs; other "
               "textures %zu bytes",
               a.pages, a.page_w, a.page_h, (size_t)in_memory * (size_t)a.page_w * (size_t)a.page_h,
               dil::font::baked_pages(), a.glyphs, dil::soft::texture_bytes());
    }
    if (g_opt.budget)
        printf(" of %zu allowed", g_opt.budget);
    printf("\n");
    if (!g_opt.bake.empty())
    {
        if (dil::font::write_baked(g_opt.bake.c_str()))
            printf("glyphs baked: %s\n", g_opt.bake.c_str());
        else
            dil::log_error("dil", "%s could not be written", g_opt.bake.c_str());
    }
    if (g_hwnd)
        DestroyWindow(g_hwnd);
    g_hwnd = nullptr;
}

} // namespace

int main(int argc, char** argv)
{
    QueryPerformanceFrequency(&g_freq);
    QueryPerformanceCounter(&g_start);
    parse(argc, argv);
    dil::embedded::Board b;
    b.begin     = &board_begin;
    b.flush     = &board_flush;
    b.frame_end = &board_frame_end;
    b.poll      = &board_poll;
    b.now       = &now_seconds;
    b.wait      = &board_wait;
    b.wake      = &board_wake;
    b.end       = &board_end;
    return dil::embedded::run(b, argc, argv);
}

#endif // _WIN32
