# v5: `dil-preview --tap x,y`, a press and a release at a point on the device.
#
# Added to check tap dispatch without a hand on a mouse: stage 4 switches a
# StackLayout by taps, stage 5 toggles mirroring, and on 2026-09-15 taps on the
# phone stopped registering and it had to be settled whether DIL or the input
# path was at fault. The events go in as a touch screen's do -- ImGui trickles
# a touch's position and its button into separate frames -- so the preview
# sees taps the way the phone does.
import sys
sys.path.insert(0, 'tests/runtime-layout')
from patchlib import patch

P = 'dil/preview/dil_preview.cpp'
patch(P, [
('''    std::vector<std::string> scrolls;
''',
'''    std::vector<std::string> scrolls;

    // --tap: points in device px, tapped one after another once --tap-delay
    // has passed (and any --set-delay has been applied).
    std::vector<ImVec2> taps;
    double              tap_delay = 0.25;
    size_t              tap_next  = 0;
    int                 tap_frame = -1;
'''),
('''        else if (a == "--scroll")    scrolls.push_back(value("--scroll"));
''',
'''        else if (a == "--scroll")    scrolls.push_back(value("--scroll"));
        else if (a == "--tap")
        {
            const std::string v = value("--tap");
            float tx = 0.0f, ty = 0.0f;
            if (sscanf(v.c_str(), "%f,%f", &tx, &ty) != 2)
            {
                printf("dil-preview: --tap wants <x>,<y> in device px, not '%s'\\n", v.c_str());
                return usage();
            }
            taps.push_back(ImVec2(tx, ty));
        }
        else if (a == "--tap-delay") tap_delay = atof(value("--tap-delay").c_str());
'''),
('''        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplWin32_NewFrame();
''',
'''        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplWin32_NewFrame();

        // A scripted tap: after the backend has queued the real mouse, so these
        // come later in the queue and win. Position every frame of it, the
        // press two frames in and the release four after, as a finger's
        // events arrive from the Android backend.
        if (tap_next < taps.size() && set_delay <= 0.0 && ImGui::GetTime() >= tap_delay &&
            g.device.w > 0.0f)
        {
            ImGuiIO&     tio = ImGui::GetIO();
            const ImVec2 p   = taps[tap_next];
            tio.AddMouseSourceEvent(ImGuiMouseSource_TouchScreen);
            tio.AddMousePosEvent(g.device.x + p.x * g.zoom, g.device.y + p.y * g.zoom);
            ++tap_frame;
            if (tap_frame == 2)
                tio.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
            if (tap_frame == 6)
                tio.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
            if (tap_frame == 12)
            {
                printf("dil-preview: tapped %.0f,%.0f\\n", (double)p.x, (double)p.y);
                ++tap_next;
                tap_frame = -1;
            }
        }
'''),
])
