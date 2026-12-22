#!/usr/bin/env python3
"""v8 stage 5, preview: what each frame asked for, shown in the inspector and
written into --dump-inspect. The preview still draws every frame; it counts the
frames a host that listened would have drawn -- the ones the frame before asked
for, the ones a deadline fell in, and the ones with input or a change the
preview made itself -- beside the frames it drew. Applied once; see patch.py.
"""
from patch import edit

P = "dil/preview/dil_preview.cpp"

edit(P, """    std::vector<FrameRecord> frames;
    std::string              dump_path;
""", """    std::vector<FrameRecord> frames;
    std::string              dump_path;

    // v8 stage 5. What the frame just drawn asked for, and a tally: frames
    // drawn, frames a host that listened would have drawn -- asked for by the
    // frame before, due by a deadline, or with input or a change the preview
    // made itself -- and frames that asked for the next one. `need_log` has a
    // character a frame: '.' idle, 'd' a deadline or input, 'n' asked for.
    dil::FrameWants wants;
    long            drawn  = 0;
    long            needed = 0;
    long            asked  = 0;
    bool            poked  = true;   // the preview changed something itself
    dil::Rect       last_device{};
    std::string     need_log;
""")

edit(P, """void apply_set(const std::string& name, const std::string& text)
{
    const dil::TypeInfo* t = g.screen ? g.screen->type_info() : nullptr;""", """void apply_set(const std::string& name, const std::string& text)
{
    g.poked = true;
    const dil::TypeInfo* t = g.screen ? g.screen->type_info() : nullptr;""")

edit(P, """void reload_now()
{
    LARGE_INTEGER freq, t0, t1;""", """void reload_now()
{
    g.poked = true;
    LARGE_INTEGER freq, t0, t1;""")

edit(P, """void scroll_to(const std::string& id, float dp)
{
    const dil::TypeInfo* t = g.screen ? g.screen->type_info() : nullptr;""", """void scroll_to(const std::string& id, float dp)
{
    g.poked = true;
    const dil::TypeInfo* t = g.screen ? g.screen->type_info() : nullptr;""")

edit(P, """        if (edit_value(p.name, v))
            p.set(g.screen, v);""", """        if (edit_value(p.name, v))
        {
            p.set(g.screen, v);
            g.poked = true;
        }""")

edit(P, """        g.screen->build(f.ctx);
        dil::end(f);
    }""", """        g.screen->build(f.ctx);
        dil::end(f);

        // Would a host that listened have drawn this frame, and what does it
        // ask of the next?
        const double now   = ImGui::GetTime();
        const bool   moved = g.device.x != g.last_device.x || g.device.y != g.last_device.y ||
                             g.device.w != g.last_device.w || g.device.h != g.last_device.h;
        const bool   due   = g.wants.next || g.wants.at <= now || f.ctx.event_count > 0 ||
                             g.poked || moved;
        g.last_device = g.device;
        g.poked       = false;
        g.wants       = dil::take_frame_wants();
        ++g.drawn;
        if (due)
            ++g.needed;
        if (g.wants.next)
            ++g.asked;
        if (g.need_log.size() < 100000)
            g.need_log.push_back(g.wants.next ? 'n' : due ? 'd' : '.');
    }""")

edit(P, """        ImGui::TextDisabled("%d measures, %d arranges, %.2f ms/frame",
                            n.measures, n.arranges,
                            (double)(ImGui::GetIO().DeltaTime * 1000.0f));
    }
""", """        ImGui::TextDisabled("%d measures, %d arranges, %.2f ms/frame",
                            n.measures, n.arranges,
                            (double)(ImGui::GetIO().DeltaTime * 1000.0f));
    }

    // ---- frame scheduling (v8 stage 5) -----------------------------------------
    {
        const double now = ImGui::GetTime();
        if (g.wants.next)
            ImGui::Text("next frame: asked for");
        else if (g.wants.at < dil::kNever)
            ImGui::Text("next frame: in %.0f ms", (g.wants.at - now) * 1000.0);
        else
            ImGui::Text("next frame: not needed");
        // The last second's worth of frames.
        int seen = 0, need = 0, ask = 0;
        for (size_t i = g.need_log.size(); i-- > 0 && seen < 60; ++seen)
        {
            need += g.need_log[i] != '.';
            ask  += g.need_log[i] == 'n';
        }
        ImGui::TextDisabled("last %d frames: %d needed, %d asked for the next", seen, need, ask);
        ImGui::TextDisabled("all: %ld drawn, %ld needed, %ld asked", g.drawn, g.needed, g.asked);
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("The preview draws every frame. 'needed' counts the ones a host\\n"
                              "that listened would have drawn: asked for by the frame before,\\n"
                              "due by a timer, a blink or a GIF, or with input.");
    }
""")

edit(P, """    fclose(f);
    printf("dil-preview: wrote %s (%d frames that did work)\\n", path, (int)g.frames.size());""",
"""    // v8 stage 5: what each frame asked for.
    fprintf(f, "\\n# frame scheduling: frames drawn, needed by a host that listened, and\\n"
               "# asking for the next; then one character a frame: '.' idle, 'd' a\\n"
               "# deadline or input, 'n' asked for the next\\n");
    fprintf(f, "scheduling drawn %ld needed %ld asked %ld\\n", g.drawn, g.needed, g.asked);
    fprintf(f, "need %s\\n", g.need_log.c_str());

    fclose(f);
    printf("dil-preview: wrote %s (%d frames that did work)\\n", path, (int)g.frames.size());""")
