#!/usr/bin/env python3
"""v8 stage 5, preview: the frame-scheduling lines move out of the inspector,
below the long property list, into a section of their own near the top of the
panel, where they can be seen without scrolling. Applied once; see patch.py.
"""
from patch import edit

P = "dil/preview/dil_preview.cpp"

BLOCK = """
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
"""

edit(P, BLOCK, "")

edit(P, """    ImGui::SeparatorText("font");""", """    // v8 stage 5: what the frame just drawn asked for, and how many frames a
    // host that listened would have drawn. The preview draws every one.
    ImGui::SeparatorText("frames");
    {
        const double now = ImGui::GetTime();
        if (g.wants.next)
            ImGui::Text("next frame: asked for");
        else if (g.wants.at < dil::kNever)
            ImGui::Text("next frame: in %.0f ms", (g.wants.at - now) * 1000.0);
        else
            ImGui::Text("next frame: not needed");
        int seen = 0, need = 0, ask = 0;
        for (size_t i = g.need_log.size(); i-- > 0 && seen < 60; ++seen)
        {
            need += g.need_log[i] != '.';
            ask  += g.need_log[i] == 'n';
        }
        ImGui::TextDisabled("last %d: %d needed, %d asked for the next", seen, need, ask);
        ImGui::TextDisabled("all: %ld drawn, %ld needed, %ld asked", g.drawn, g.needed, g.asked);
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("The preview draws every frame. 'needed' counts the ones a host\\n"
                              "that listened would have drawn: asked for by the frame before,\\n"
                              "due by a timer, a blink or a GIF, or with input.");
    }

    ImGui::SeparatorText("font");""")
