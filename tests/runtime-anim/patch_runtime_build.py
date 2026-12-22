# v2.5 wiring: dil_anim.cpp in both runtime builds, and the preview's
# --frame-time, which locks the clock so a screenshot of an animation lands on
# the same moment every time.
import io

ROOT = '.'

def patch(path, pairs):
    p = ROOT + path
    s = io.open(p, encoding='utf-8').read()
    for i, (old, new) in enumerate(pairs):
        assert s.count(old) == 1, '%s: anchor %d found %d times' % (path, i, s.count(old))
        s = s.replace(old, new, 1)
    io.open(p, 'w', encoding='utf-8', newline='\n').write(s)
    print('patched', path)

patch('dil/CMakeLists.txt', [(
'''              "${DIL_ROOT}/runtime/dil_png.cpp")''',
'''              "${DIL_ROOT}/runtime/dil_png.cpp"
              "${DIL_ROOT}/runtime/dil_anim.cpp")''')])

patch('dil/preview/CMakeLists.txt', [(
'''    "${DIL_DIR}/runtime/dil_png.cpp"       # the decoder dilc uses too''',
'''    "${DIL_DIR}/runtime/dil_png.cpp"       # the decoder dilc uses too
    "${DIL_DIR}/runtime/dil_anim.cpp"      # easing curves, linked only when something animates''')])

patch('tests/runtime-png/syntax.ps1', [(
'''$runtime  = @('dil', 'dil_builtins', 'dil_timer', 'dil_png', 'dil_image') |''',
'''$runtime  = @('dil', 'dil_builtins', 'dil_timer', 'dil_png', 'dil_image', 'dil_anim') |''')])

patch('dil/preview/dil_preview.cpp', [
(r'''    // Batch screenshot.
    std::string shot_path;
    int         shot_after = 5;''',
r'''    // Batch screenshot.
    std::string shot_path;
    int         shot_after = 5;

    // --frame-time: seconds every frame claims to take, or 0 for real time.
    // Locks animations, Timers and scroll inertia to the frame count, so
    // --frames N always catches the same moment.
    float       frame_time = 0.0f;'''),
(r'''        "  --frames <n>           frames to draw before --shot (default: 5)\n"''',
r'''        "  --frames <n>           frames to draw before --shot (default: 5)\n"
        "  --frame-time <t>       every frame takes exactly t (16ms, 0.016s, or ms),\n"
        "                         so an animation is at the same point on the same frame\n"'''),
(r'''        else if (a == "--frames")    g.shot_after = atoi(value("--frames").c_str());''',
r'''        else if (a == "--frames")    g.shot_after = atoi(value("--frames").c_str());
        else if (a == "--frame-time")
        {
            // 16ms, 0.016s, or a bare number of milliseconds.
            const std::string v = value("--frame-time");
            double t = atof(v.c_str());
            if (v.size() >= 2 && v.compare(v.size() - 2, 2, "ms") == 0)
                t /= 1000.0;
            else if (!v.empty() && v.back() == 's')
                ;   // already seconds
            else
                t /= 1000.0;
            g.frame_time = (float)t;
        }'''),
(r'''        ImGui_ImplWin32_NewFrame();
        ImGui::NewFrame();

        draw_device();''',
r'''        ImGui_ImplWin32_NewFrame();
        // After the backend has measured the real interval, before ImGui adds
        // it to its clock: --set-delay and --shot-delay then run on the locked
        // clock too.
        if (g.frame_time > 0.0f)
            ImGui::GetIO().DeltaTime = g.frame_time;
        ImGui::NewFrame();

        draw_device();'''),
])
