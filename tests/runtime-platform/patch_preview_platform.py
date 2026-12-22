# The desktop preview as a platform host -- Screen.* from
# the simulated device, --font-scale / --dark / --settings, the clipboard and
# URL hooks, and the window's focus and minimising as Application.state.
# Applied once to dil/preview/dil_preview.cpp; kept as a record. Run from the
# repository root.
import io

p = 'dil/preview/dil_preview.cpp'
s = io.open(p, encoding='utf-8').read()


def rep(a, b):
    global s
    assert s.count(a) == 1, (s.count(a), a[:70])
    s = s.replace(a, b, 1)


rep('''    dil::desktop::set_screen(g.device);
''', '''    dil::desktop::set_screen(g.device);
    // v11 stage 3: what the screen reads as Screen.* -- the simulated device,
    // in dp. A no-op on a frame where none of it moved.
    dil::desktop::push_screen();
''')

rep('''    case WM_SIZE:
        if (wp != SIZE_MINIMIZED)
        {
            g.fb_w = LOWORD(lp);
            g.fb_h = HIWORD(lp);
        }
        return 0;
''', '''    case WM_SIZE:
        if (wp != SIZE_MINIMIZED)
        {
            g.fb_w = LOWORD(lp);
            g.fb_h = HIWORD(lp);
        }
        // v11 stage 3: minimised is the preview's "suspended", so a screen's
        // onSuspended and onActivated can be tried without a phone.
        if (wp == SIZE_MINIMIZED)
            dil::desktop::set_lifecycle(dil::app::State::Suspended);
        else if (dil::app::state() == dil::app::State::Suspended)
            dil::desktop::set_lifecycle(GetForegroundWindow() == hwnd ? dil::app::State::Active
                                                                       : dil::app::State::Inactive);
        return 0;

    // v11 stage 3: focused is active, and another window in front inactive,
    // as the reference's Dil.application.state has it on a desktop.
    case WM_ACTIVATE:
        if (!HIWORD(wp))   // not while minimised: WM_SIZE says that
            dil::desktop::set_lifecycle(LOWORD(wp) == WA_INACTIVE ? dil::app::State::Inactive
                                                                  : dil::app::State::Active);
        return DefWindowProcW(hwnd, msg, wp, lp);
''')

rep('''        "  --font <file.ttf>      the face to measure and draw with\\n"
''', '''        "  --font <file.ttf>      the face to measure and draw with\\n"
        "  --font-scale <f>       the phone's font-size setting, which `sp` follows\\n"
        "                         (default 1)\\n"
        "  --dark                 the phone's dark-mode setting on (Screen.darkMode)\\n"
        "  --settings <file>      where `persist property` is kept between runs; without\\n"
        "                         it nothing persists past the run, so a --shot always\\n"
        "                         starts from the defaults\\n"
''')

rep('''        else if (a == "--font")      g.font_cli  = value("--font");
''', '''        else if (a == "--font")      g.font_cli  = value("--font");
        else if (a == "--font-scale") dil::desktop::set_font_scale((float)atof(value("--font-scale").c_str()));
        else if (a == "--dark")       dil::desktop::set_dark(true);
        else if (a == "--settings")   dil::desktop::open_settings(value("--settings"));
''')

rep('''    if (!dil::gpu::init())
        printf("dil-preview: DIL's renderer could not start; the device will be blank\\n");
''', '''    if (!dil::gpu::init())
        printf("dil-preview: DIL's renderer could not start; the device will be blank\\n");

    // v11 stage 3: Clipboard.* through the system clipboard and
    // Dil.openUrlExternally() through the shell.
    dil::desktop::install_platform_hooks();
''')

io.open(p, 'w', encoding='utf-8', newline='').write(s)
print('ok')
