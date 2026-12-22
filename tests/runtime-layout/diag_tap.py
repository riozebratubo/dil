# TEMPORARY, v5 device-tap diagnosis (2026-09-15): logs ImGui's mouse state and
# DIL's tap flags each frame the pointer is involved. Reverted by
# tests/runtime-layout/diag_tap_revert.py once the cause is known.
import sys
sys.path.insert(0, 'tests/runtime-layout')
from patchlib import patch
patch('src/main.cpp', [(
"""    dil::Frame f = dil::begin_fullscreen(g.scale, safe);
    g_dil.build(f.ctx);
""",
"""    dil::Frame f = dil::begin_fullscreen(g.scale, safe);
    {   // DIAG-TAP (temporary)
        const ImGuiIO& dio = ImGui::GetIO();
        if (dio.MouseDown[0] || ImGui::IsMouseReleased(0) || ImGui::IsMouseClicked(0))
            LOGI("DIAG-TAP pos %.0f,%.0f clickedpos %.0f,%.0f down %d clicked %d released %d hovered %d tapped %d dragging %d thr %.1f src %d",
                 dio.MousePos.x, dio.MousePos.y, dio.MouseClickedPos[0].x, dio.MouseClickedPos[0].y,
                 (int)dio.MouseDown[0], (int)ImGui::IsMouseClicked(0), (int)ImGui::IsMouseReleased(0),
                 (int)f.ctx.hovered, (int)f.ctx.tapped, (int)f.ctx.dragging, dio.MouseDragThreshold,
                 (int)dio.MouseSource);
    }
    g_dil.build(f.ctx);
""")])
