import sys
sys.path.insert(0, 'tests/runtime-visuals')
from patch import edit

# ---- a permanent, cheap account of what a frame did -----------------------
edit('dil/render/dil_gpu.h',
'''void render(const DrawList& dl, int fb_w, int fb_h);''',
'''void render(const DrawList& dl, int fb_w, int fb_h);

// What the last render() did with layers: how many it drew, how many it took
// from last frame unchanged, and how many effect passes it ran. For the
// inspector, and for finding out why a frame was slow.
struct FrameStats
{
    int layers_drawn  = 0;
    int layers_cached = 0;
    int effect_passes = 0;
};
const FrameStats& last_stats();''')

edit('dil/render/dil_gl.cpp',
'''int  generation() { return be().gen; }
bool ready()      { return be().ready; }''',
'''int  generation() { return be().gen; }
bool ready()      { return be().ready; }

namespace {
FrameStats g_stats;
}

const FrameStats& last_stats() { return g_stats; }''')

edit('dil/render/dil_gl.cpp',
'''    const std::vector<DrawPass>& passes = dl.passes();
    free_targets();''',
'''    const std::vector<DrawPass>& passes = dl.passes();
    free_targets();
    g_stats = FrameStats{};''')

edit('dil/render/dil_gl.cpp',
'''            if (hit[pi])
                continue;   // last frame's texture is this frame's
''',
'''            if (hit[pi])
            {
                ++g_stats.layers_cached;
                continue;   // last frame's texture is this frame's
            }
            if (pi > 0)
                ++g_stats.layers_drawn;
''')

edit('dil/render/dil_gl.cpp',
'''            made[(size_t)cmd.tex_pass] = result;
            glEnable(GL_BLEND);
            glEnable(GL_SCISSOR_TEST);''',
'''            made[(size_t)cmd.tex_pass] = result;
            ++g_stats.effect_passes;
            glEnable(GL_BLEND);
            glEnable(GL_SCISSOR_TEST);''')

# ---- TEMPORARY: where a slow frame's time went ----------------------------
edit('src/main.cpp',
'''    ImGui_ImplOpenGL3_NewFrame();
    ImGui_ImplAndroid_NewFrame();
    ImGui::NewFrame();
    BuildUI();
    ImGui::Render();
    UpdateSoftKeyboard();

    const int fb_w = (int)io.DisplaySize.x;
    const int fb_h = (int)io.DisplaySize.y;
    glViewport(0, 0, fb_w, fb_h);
    glClearColor(0.06f, 0.06f, 0.07f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);

    // DIL's screen covers everything, so it goes down first and the "Gallery"
    // button ImGui draws over it lands on top. Two renderers in one frame until
    // v11 stage 4 takes the gallery away.
    if (g.show_dil)
        dil::gpu::render(dil::draw_list(), fb_w, fb_h);
    ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
    eglSwapBuffers(g.display, g.surface);
}''',
'''    // TIMING-EXPERIMENT (temporary): where a slow frame's time goes.
    auto now_ms = []() {
        timespec ts;
        clock_gettime(CLOCK_MONOTONIC, &ts);
        return ts.tv_sec * 1000.0 + ts.tv_nsec / 1.0e6;
    };
    const double t0 = now_ms();

    ImGui_ImplOpenGL3_NewFrame();
    ImGui_ImplAndroid_NewFrame();
    ImGui::NewFrame();
    BuildUI();
    ImGui::Render();
    UpdateSoftKeyboard();
    const double t1 = now_ms();

    const int fb_w = (int)io.DisplaySize.x;
    const int fb_h = (int)io.DisplaySize.y;
    glViewport(0, 0, fb_w, fb_h);
    glClearColor(0.06f, 0.06f, 0.07f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);

    // DIL's screen covers everything, so it goes down first and the "Gallery"
    // button ImGui draws over it lands on top. Two renderers in one frame until
    // v11 stage 4 takes the gallery away.
    if (g.show_dil)
        dil::gpu::render(dil::draw_list(), fb_w, fb_h);
    glFinish();   // TIMING-EXPERIMENT
    const double t2 = now_ms();
    ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
    glFinish();   // TIMING-EXPERIMENT
    const double t3 = now_ms();
    eglSwapBuffers(g.display, g.surface);
    const double t4 = now_ms();

    const dil::gpu::FrameStats& st = dil::gpu::last_stats();
    if (t4 - t0 > 12.0 || st.layers_drawn > 0)
        __android_log_print(ANDROID_LOG_INFO, "diltime",
                            "frame %.1f ms: build %.1f, dil %.1f, imgui %.1f, swap %.1f"
                            " | layers drawn %d cached %d, effect passes %d",
                            t4 - t0, t1 - t0, t2 - t1, t3 - t2, t4 - t3,
                            st.layers_drawn, st.layers_cached, st.effect_passes);
}''')

print('ok')
