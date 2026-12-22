# v6 stage 4: what routing did with each key, by serial, instead of a list of
# unaccepted presses -- a host that holds a key event until DIL has routed it
# (Android: finish it handled or not) needs to know which event each result is.
#
#   python tests/runtime-input/stage4_keyresults.py
from patchlib import patch

patch('dil/runtime/dil_input.h', [
    ("    bool          auto_repeat = false;\n",
     "    bool          auto_repeat = false;\n"
     "    uint32_t      serial   = 0;             // ...and what input::key() returned for it\n"),

    ("// it is the keyboard repeating a held key.\n"
     "void key(bool down, int key, int modifiers, const char* text, bool auto_repeat, double time);\n",
     "// it is the keyboard repeating a held key. Returns the key's serial, which\n"
     "// key_results() reports it by.\n"
     "uint32_t key(bool down, int key, int modifiers, const char* text, bool auto_repeat, double time);\n"),

    ("// What the last routed frame did with its keys: the presses nobody accepted,\n"
     "// for a host that gives such a key back to its system -- Android's Back and\n"
     "// volume keys -- and whether a key could reach anything at all: an item with\n"
     "// active focus, or an enabled Shortcut.\n"
     "const std::vector<int>& unaccepted_presses();\n"
     "bool                    wants_keys();\n"
     "\n"
     "// Routing's half: what happened to one key.\n"
     "void note_key(int key, bool press, bool accepted);\n",
     "// What the last routed frame did with its keys, in the order it routed them:\n"
     "// for a host that hands a key nobody accepted back to its system -- Android's\n"
     "// Back and volume keys, the preview's Escape. And whether a key could reach\n"
     "// anything at all: an item with active focus, or an enabled Shortcut.\n"
     "struct KeyResult\n"
     "{\n"
     "    uint32_t serial;\n"
     "    int      key;\n"
     "    bool     press;\n"
     "    bool     accepted;\n"
     "};\n"
     "const std::vector<KeyResult>& key_results();\n"
     "bool                          wants_keys();\n"
     "\n"
     "// Routing's half: what happened to one key.\n"
     "void note_key(const InputEvent& e, bool accepted);\n"),
])

patch('dil/runtime/dil_input.cpp', [
    ("// The presses the frame being routed left unaccepted, and whether keys had\n"
     "// anywhere to go in the frame routed last.\n"
     "std::vector<int> g_unaccepted;\n"
     "bool             g_key_focus = false;\n",
     "// What the frame being routed did with its keys, the serial the next key\n"
     "// gets, and whether keys had anywhere to go in the frame routed last.\n"
     "std::vector<KeyResult> g_key_results;\n"
     "uint32_t               g_key_serial = 0;\n"
     "bool                   g_key_focus  = false;\n"),

    ("void key(bool down, int code, int modifiers, const char* text, bool auto_repeat, double time)\n",
     "uint32_t key(bool down, int code, int modifiers, const char* text, bool auto_repeat, double time)\n"),

    ("        e.text[n] = 0;\n"
     "    }\n"
     "    push(e);\n"
     "}\n",
     "        e.text[n] = 0;\n"
     "    }\n"
     "    e.serial = ++g_key_serial;\n"
     "    push(e);\n"
     "    return e.serial;\n"
     "}\n"),

    ("    g_unaccepted.clear();\n",
     "    g_key_results.clear();\n"),

    ("const std::vector<int>& unaccepted_presses()\n"
     "{\n"
     "    return g_unaccepted;\n"
     "}\n",
     "const std::vector<KeyResult>& key_results()\n"
     "{\n"
     "    return g_key_results;\n"
     "}\n"),

    ("void note_key(int code, bool press, bool accepted)\n"
     "{\n"
     "    if (press && !accepted)\n"
     "        g_unaccepted.push_back(code);\n"
     "}\n",
     "void note_key(const InputEvent& e, bool accepted)\n"
     "{\n"
     "    g_key_results.push_back({ e.serial, e.key, e.kind == InputKind::KeyPress, accepted });\n"
     "}\n"),
])

patch('dil/runtime/dil_focus.cpp', [
    ("        input::note_key(ev.key, true, true);\n",
     "        input::note_key(e, true);\n"),
    ("    input::note_key(ev.key, press, accepted);\n",
     "    input::note_key(e, accepted);\n"),

    ("    modifiers &= ~keys::KeypadModifier;\n"
     "    for (const Combo& k : combos)\n"
     "        if (k.key == key && k.modifiers == modifiers)\n"
     "            return true;\n",
     "    modifiers &= ~keys::KeypadModifier;\n"
     "    for (const Combo& k : combos)\n"
     "        if (k.modifiers == modifiers && (k.key == key || (key == keys::Key_Backtab && k.key == keys::Key_Tab)))\n"
     "            return true;\n"),
])
