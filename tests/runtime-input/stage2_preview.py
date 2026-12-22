# v6 stage 2 in the preview: two more scripted gestures, so hovering and the
# wheel can be checked from a script rather than by hand.
#
#   python tests/runtime-input/stage2_preview.py
from patchlib import patch

F = 'dil/preview/dil_preview.cpp'

patch(F, [
    ("    struct Gesture\n"
     "    {\n"
     "        char   kind = 't';   // 't' a tap, 's' a swipe\n"
     "        ImVec2 from{};        // device px\n"
     "        ImVec2 to{};\n"
     "        float  ms = 0.0f;     // how long a swipe takes\n"
     "    };\n",
     "    struct Gesture\n"
     "    {\n"
     "        char   kind = 't';   // 't' a tap, 's' a swipe, 'h' a hover, 'w' a wheel\n"
     "        ImVec2 from{};        // device px\n"
     "        ImVec2 to{};\n"
     "        float  ms = 0.0f;     // how long a swipe takes, or the notches of a wheel\n"
     "    };\n"),

    ("    if (gs.kind == 't')\n",
     "    if (gs.kind == 'h')\n"
     "    {\n"
     "        // A pointer that hovers there, and stays: a handler hears it every\n"
     "        // frame, as it would from a mouse resting on the phone's screen.\n"
     "        const ImVec2 p = at(gs.from);\n"
     "        dil::input::hover(p.x, p.y, ImGui::GetTime());\n"
     "        if (f < 6)\n"
     "            return;\n"
     "        printf(\"dil-preview: hovering %.0f,%.0f\\n\", (double)gs.from.x, (double)gs.from.y);\n"
     "        ++g.gesture_next;\n"
     "        g.gesture_frame = 0;\n"
     "        return;\n"
     "    }\n"
     "\n"
     "    if (gs.kind == 'w')\n"
     "    {\n"
     "        const ImVec2 p = at(gs.from);\n"
     "        if (f == 2)\n"
     "            dil::input::wheel(p.x, p.y, 0.0f, gs.ms, ImGui::GetTime());\n"
     "        if (f < 6)\n"
     "            return;\n"
     "        printf(\"dil-preview: %.0f notches at %.0f,%.0f\\n\", (double)gs.ms,\n"
     "               (double)gs.from.x, (double)gs.from.y);\n"
     "        ++g.gesture_next;\n"
     "        g.gesture_frame = 0;\n"
     "        return;\n"
     "    }\n"
     "\n"
     "    if (gs.kind == 't')\n"),

    ('        "  --tap-delay <s>        wait before the first --tap or --swipe (default 0.25)\\n"\n',
     '        "  --hover <x>,<y>        hover there, as a mouse would, and stay; repeatable\\n"\n'
     '        "  --wheel <x>,<y>,<n>    n wheel notches there, positive away from the user\\n"\n'
     '        "  --tap-delay <s>        wait before the first gesture (default 0.25)\\n"\n'),

    ('        else if (a == "--swipe")\n',
     '        else if (a == "--hover" || a == "--wheel")\n'
     '        {\n'
     '            const bool        turning = a == "--wheel";\n'
     '            const std::string v       = value(turning ? "--wheel" : "--hover");\n'
     '            App::Gesture      gs;\n'
     '            gs.kind = turning ? \'w\' : \'h\';\n'
     '            const int fields = turning ? 3 : 2;\n'
     '            if (sscanf(v.c_str(), "%f,%f,%f", &gs.from.x, &gs.from.y, &gs.ms) != fields)\n'
     '            {\n'
     '                printf("dil-preview: %s wants %s in device px, not \'%s\'\\n", a.c_str(),\n'
     '                       turning ? "<x>,<y>,<notches>" : "<x>,<y>", v.c_str());\n'
     '                return usage();\n'
     '            }\n'
     '            g.gestures.push_back(gs);\n'
     '        }\n'
     '        else if (a == "--swipe")\n'),
])
