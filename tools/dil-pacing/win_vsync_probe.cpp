// Probe: is the Windows host's animation clock smooth?
//
// Reproduces what dil_app_win32.cpp does each frame -- a flip-sequential
// D3D11 swap chain presented with sync interval 1, DWM's last vblank read at
// the top of the frame (composition_vsync), dil::FramePacer stepping on it --
// and checks each frame's animation time against the refresh DXGI says it was
// actually shown on (GetFrameStatistics). A frame whose animation time moved
// by a different number of periods than the screen did is a visible bump.
//
//   win_vsync_probe [--frames N] [--mode host|wall|waitable|stats]
//     host     : what the host does today (DWM vblank + FramePacer)
//     wall     : wall clock at the top of the frame, through FramePacer
//     waitable : frame-latency waitable object (latency 1), wait, then as host
//     stats    : dt from DXGI's own refresh count of the last shown frame
#include <windows.h>
#include <d3d11.h>
#include <dxgi1_3.h>
#include <dwmapi.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <math.h>
#include <vector>
#include <map>

#include "dil/runtime/dil_pacing.h"

#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "dxgi.lib")
#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "user32.lib")

static double qpc_now()
{
    static LARGE_INTEGER f = [] { LARGE_INTEGER x; QueryPerformanceFrequency(&x); return x; }();
    LARGE_INTEGER q;
    QueryPerformanceCounter(&q);
    return (double)q.QuadPart / (double)f.QuadPart;
}

// Copy of dil::desktop::win32::composition_vsync.
static bool composition_vsync(double now, double* vsync, double* period)
{
    DWM_TIMING_INFO t{};
    t.cbSize = sizeof t;
    if (FAILED(DwmGetCompositionTimingInfo(nullptr, &t)) || t.qpcVBlank == 0 || t.rateRefresh.uiNumerator == 0)
        return false;
    LARGE_INTEGER f, q;
    QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&q);
    const double age = (double)((LONGLONG)q.QuadPart - (LONGLONG)t.qpcVBlank) / (double)f.QuadPart;
    *vsync  = now - age;
    *period = (double)t.rateRefresh.uiDenominator / (double)t.rateRefresh.uiNumerator;
    return true;
}

static LRESULT CALLBACK wndproc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    if (m == WM_DESTROY)
        PostQuitMessage(0);
    return DefWindowProcW(h, m, w, l);
}

int main(int argc, char** argv)
{
    int         frames = 600;
    const char* mode   = "host";
    for (int i = 1; i < argc; ++i)
    {
        if (!strcmp(argv[i], "--frames") && i + 1 < argc)
            frames = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--mode") && i + 1 < argc)
            mode = argv[++i];
    }
    const bool waitable = !strcmp(mode, "waitable");
    const bool wall     = !strcmp(mode, "wall");
    const bool stats    = !strcmp(mode, "stats");

    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    WNDCLASSW wc{};
    wc.lpfnWndProc   = wndproc;
    wc.hInstance     = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"vsyncprobe";
    wc.hCursor       = LoadCursor(nullptr, IDC_ARROW);
    RegisterClassW(&wc);
    HWND hwnd = CreateWindowExW(WS_EX_TOPMOST, wc.lpszClassName, L"vsync probe", WS_OVERLAPPEDWINDOW | WS_VISIBLE,
                                100, 100, 600, 400, nullptr, nullptr, wc.hInstance, nullptr);

    ID3D11Device*        dev = nullptr;
    ID3D11DeviceContext* ctx = nullptr;
    D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0,
                      D3D11_SDK_VERSION, &dev, nullptr, &ctx);
    IDXGIDevice*   dxdev = nullptr;
    IDXGIAdapter*  adp   = nullptr;
    IDXGIFactory2* fac   = nullptr;
    dev->QueryInterface(IID_PPV_ARGS(&dxdev));
    dxdev->GetAdapter(&adp);
    adp->GetParent(IID_PPV_ARGS(&fac));

    DXGI_SWAP_CHAIN_DESC1 d{};
    d.Width = 600; d.Height = 400;
    d.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    d.SampleDesc.Count = 1;
    d.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    d.BufferCount = 2;
    d.Scaling     = DXGI_SCALING_NONE;
    d.SwapEffect  = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
    d.AlphaMode   = DXGI_ALPHA_MODE_IGNORE;
    if (waitable)
        d.Flags = DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT;
    IDXGISwapChain1* swap = nullptr;
    if (FAILED(fac->CreateSwapChainForHwnd(dev, hwnd, &d, nullptr, nullptr, &swap)))
    {
        printf("no swap chain\n");
        return 1;
    }
    HANDLE latency = nullptr;
    if (waitable)
    {
        IDXGISwapChain2* s2 = nullptr;
        swap->QueryInterface(IID_PPV_ARGS(&s2));
        s2->SetMaximumFrameLatency(1);
        latency = s2->GetFrameLatencyWaitableObject();
        s2->Release();
    }
    ID3D11Texture2D*        bb  = nullptr;
    ID3D11RenderTargetView* rtv = nullptr;
    swap->GetBuffer(0, IID_PPV_ARGS(&bb));
    dev->CreateRenderTargetView(bb, nullptr, &rtv);
    bb->Release();

    dil::FramePacer pacer;
    double          period   = 1.0 / 60.0;
    double          anim     = 0.0;   // the animation clock: sum of dt
    std::map<UINT, double> anim_at;   // present count -> animation time it drew
    std::vector<std::pair<UINT, UINT>> shown;   // (present count, refresh count)
    std::vector<double> dts, ages;
    UINT last_stats_refresh = 0;
    UINT present_no = 0;
    const double t0 = qpc_now();

    for (int f = 0; f < frames; ++f)
    {
        MSG msg;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE))
        {
            if (msg.message == WM_QUIT)
                return 0;
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        if (latency)
            WaitForSingleObjectEx(latency, 1000, TRUE);

        const double now = qpc_now();
        double vb = 0.0, per = 0.0;
        float dt;
        if (stats)
        {
            DXGI_FRAME_STATISTICS st{};
            dt = 1.0f / 60.0f;
            if (SUCCEEDED(swap->GetFrameStatistics(&st)) && st.SyncRefreshCount)
            {
                if (last_stats_refresh)
                {
                    // The screen has moved on this many refreshes since the
                    // last frame; one ahead in the steady state.
                    UINT k = st.SyncRefreshCount - last_stats_refresh;
                    dt = (float)((k ? k : 1) * period);
                }
                last_stats_refresh = st.SyncRefreshCount;
            }
            if (composition_vsync(now, &vb, &per))
                period = per;
        }
        else if (!wall && composition_vsync(now, &vb, &per))
        {
            pacer.set_period(per);
            period = per;
            ages.push_back(now - vb);
            dt = pacer.step(now, vb);
        }
        else
        {
            // DWM's refresh rate, but not its vblank time.
            if (composition_vsync(now, &vb, &per))
            {
                pacer.set_period(per);
                period = per;
            }
            dt = pacer.step(now);
        }
        anim += dt;
        dts.push_back(dt);

        // Something drawn, as the host draws something.
        const float c = (float)(0.5 + 0.5 * sin(anim * 6.28));
        const float col[4] = { c, 0.2f, 1.0f - c, 1.0f };
        ctx->OMSetRenderTargets(1, &rtv, nullptr);
        ctx->ClearRenderTargetView(rtv, col);
        swap->Present(1, 0);
        UINT pc = 0;
        swap->GetLastPresentCount(&pc);
        anim_at[pc] = anim;
        ++present_no;

        DXGI_FRAME_STATISTICS st{};
        if (SUCCEEDED(swap->GetFrameStatistics(&st)) && st.PresentCount)
            if (shown.empty() || shown.back().first != st.PresentCount)
                shown.push_back({ st.PresentCount, st.PresentRefreshCount });
    }

    // Each shown frame against the one before it: did the animation move by
    // as many periods as the screen did?
    int bumps = 0, pairs = 0, repeats = 0;
    double worst = 0.0;
    for (size_t i = 1; i < shown.size(); ++i)
    {
        auto a = anim_at.find(shown[i - 1].first), b = anim_at.find(shown[i].first);
        if (a == anim_at.end() || b == anim_at.end())
            continue;
        const double screen = (double)(shown[i].second - shown[i - 1].second) * period;
        const double moved  = b->second - a->second;
        const UINT   gap    = shown[i].first - shown[i - 1].first;
        if (gap != 1)
            continue;   // statistics skipped a present: no pair to compare
        ++pairs;
        if (shown[i].second == shown[i - 1].second)
            ++repeats;
        const double err = fabs(moved - screen);
        if (err > 0.5 * period)
            ++bumps;
        if (err > worst)
            worst = err;
    }
    int hist[5] = {};
    for (double v : dts)
    {
        int k = (int)floor(v / period + 0.5);
        hist[k < 0 ? 0 : k > 4 ? 4 : k]++;
    }
    double amin = 1e9, amax = -1e9;
    for (double a : ages) { if (a < amin) amin = a; if (a > amax) amax = a; }
    const double elapsed = qpc_now() - t0;
    UINT refreshes = shown.size() > 1 ? shown.back().second - shown.front().second : 0;
    printf("mode=%s period=%.3fms frames=%d elapsed=%.0fms refreshes=%u anim=%.0fms\n", mode, period * 1000.0,
           frames, elapsed * 1000.0, refreshes, anim * 1000.0);
    printf("dt in periods: 0:%d 1:%d 2:%d 3:%d 4+:%d\n", hist[0], hist[1], hist[2], hist[3], hist[4]);
    if (!ages.empty())
        printf("vblank age at read: %.2f..%.2f ms\n", amin * 1000.0, amax * 1000.0);
    printf("shown-frame pairs=%d bumps(>half period)=%d (%.1f%%) worst=%.2fms same-refresh=%d\n", pairs, bumps,
           pairs ? 100.0 * bumps / pairs : 0.0, worst * 1000.0, repeats);
    return 0;
}
