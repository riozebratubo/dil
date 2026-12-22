# A component the app declares as a global -- `ui::MainScreen g_dil;` in
# src/main.cpp -- is constructed before the translation units it uses have run
# their own initialisers, so a handler or a DropArea registering itself from its
# constructor was writing into a vector that dil_input.cpp and dil_drop.cpp then
# constructed empty. On the device the hover list and the drop list came out
# empty and nothing ever hovered or was dropped on; in the preview, where a
# component is created while the program runs, both worked.
#
# Same cure as dil_image.cpp's texture cache, which met this years earlier:
# construct on first use.
#
#   python tests/runtime-input/fix_registries.py
from patchlib import patch

patch('dil/runtime/dil_input.cpp', [
    ("// Every attached handler that asked to hear a hovering pointer. They are told\n"
     "// where it is whether or not it is over them, so one that was hovered hears\n"
     "// that it no longer is.\n"
     "std::vector<PointerHandler*> g_hoverers;\n",
     "// Every attached handler that asked to hear a hovering pointer. They are told\n"
     "// where it is whether or not it is over them, so one that was hovered hears\n"
     "// that it no longer is.\n"
     "//\n"
     "// Constructed on first use: a component the app holds as a global attaches its\n"
     "// handlers before this file's initialisers have run, and a plain vector here\n"
     "// would be emptied out from under them.\n"
     "std::vector<PointerHandler*>& hoverers()\n"
     "{\n"
     "    static std::vector<PointerHandler*> v;\n"
     "    return v;\n"
     "}\n"),

    ("    // A copy: a handler told it is hovered may do anything, this list included.\n"
     "    std::vector<PointerHandler*> listeners = g_hoverers;\n",
     "    // A copy: a handler told it is hovered may do anything, this list included.\n"
     "    std::vector<PointerHandler*> listeners = hoverers();\n"),

    ("    for (size_t i = g_hoverers.size(); i-- > 0;)\n"
     "        if (g_hoverers[i] == this)\n"
     "            g_hoverers.erase(g_hoverers.begin() + (long)i);\n",
     "    for (size_t i = hoverers().size(); i-- > 0;)\n"
     "        if (hoverers()[i] == this)\n"
     "            hoverers().erase(hoverers().begin() + (long)i);\n"),

    ("    if (!wants_hover)\n"
     "        return;\n"
     "    for (PointerHandler* h : g_hoverers)\n"
     "        if (h == this)\n"
     "            return;\n"
     "    g_hoverers.push_back(this);\n",
     "    if (!wants_hover)\n"
     "        return;\n"
     "    for (PointerHandler* h : hoverers())\n"
     "        if (h == this)\n"
     "            return;\n"
     "    hoverers().push_back(this);\n"),

    # A host that stops showing DIL mid-gesture also stops hovering.
    ("void reset()\n"
     "{\n"
     "    g_queue.clear();\n"
     "    const Ctx none{};\n"
     "    for (EventPoint& p : g_points)\n"
     "        if (p.id >= 0)\n"
     "            cancel_point(none, p);\n"
     "}\n",
     "void reset()\n"
     "{\n"
     "    g_queue.clear();\n"
     "    const Ctx none{};\n"
     "    for (EventPoint& p : g_points)\n"
     "        if (p.id >= 0)\n"
     "            cancel_point(none, p);\n"
     "\n"
     "    g_hover_in = false;\n"
     "    const std::vector<PointerHandler*> listeners = hoverers();\n"
     "    for (PointerHandler* h : listeners)\n"
     "        h->handle_hover(none, ImVec2(-1.0e9f, -1.0e9f), false);\n"
     "}\n"),
])

patch('dil/runtime/dil_drop.cpp', [
    ("// Every DropArea that exists, in the order they were made -- which for a screen\n"
     "// written top to bottom is the order they are painted in, so the last one that\n"
     "// contains the drag is the one on top.\n"
     "std::vector<DropArea*> g_areas;\n",
     "// Every DropArea that exists, in the order they were made -- which for a screen\n"
     "// written top to bottom is the order they are painted in, so the last one that\n"
     "// contains the drag is the one on top.\n"
     "//\n"
     "// Constructed on first use: a component the app holds as a global builds its\n"
     "// DropAreas before this file's initialisers have run, and a plain vector here\n"
     "// would be emptied out from under them.\n"
     "std::vector<DropArea*>& areas()\n"
     "{\n"
     "    static std::vector<DropArea*> v;\n"
     "    return v;\n"
     "}\n"),

    ("    for (size_t i = g_areas.size(); i-- > 0;)\n"
     "    {\n"
     "        DropArea* const a = g_areas[i];\n",
     "    for (size_t i = areas().size(); i-- > 0;)\n"
     "    {\n"
     "        DropArea* const a = areas()[i];\n"),

    ("    g_areas.push_back(this);\n", "    areas().push_back(this);\n"),

    ("    for (size_t i = g_areas.size(); i-- > 0;)\n"
     "        if (g_areas[i] == this)\n"
     "            g_areas.erase(g_areas.begin() + (long)i);\n",
     "    for (size_t i = areas().size(); i-- > 0;)\n"
     "        if (areas()[i] == this)\n"
     "            areas().erase(areas().begin() + (long)i);\n"),

    ("             (int)d.keys.size(), (int)g_areas.size(), onto ? \"landed\" : \"nothing there\");\n",
     "             (int)d.keys.size(), (int)areas().size(), onto ? \"landed\" : \"nothing there\");\n"),
])
