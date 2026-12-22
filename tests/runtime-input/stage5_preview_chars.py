# v6 stage 5, the preview: what a key types is the WM_CHAR that TranslateMessage
# has already queued for it -- the keyboard layout and dead keys applied, so ' then
# e types é -- looked at and left in the queue for ImGui, rather than ToUnicode
# asked without the state a dead key leaves behind.
#
#   python tests/runtime-input/stage5_preview_chars.py
from patchlib import patch

patch('dil/preview/dil_preview.cpp', [
    ("void feed_key(UINT msg, WPARAM wp, LPARAM lp)\n",
     "void feed_key(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)\n"),

    ("    // What it types, without disturbing a dead key the next message needs.\n"
     "    char text[8] = {};\n"
     "    BYTE state[256];\n"
     "    if (down && ::GetKeyboardState(state))\n"
     "    {\n"
     "        wchar_t   wide[4];\n"
     "        const int n = ::ToUnicode((UINT)wp, (UINT)((lp >> 16) & 0xff), state, wide, 4, 0x4);\n"
     "        if (n > 0)\n"
     "            ::WideCharToMultiByte(CP_UTF8, 0, wide, n, text, sizeof(text) - 1, nullptr, nullptr);\n"
     "    }\n",
     "    // What it types: the character TranslateMessage has already queued behind\n"
     "    // this key, with the layout and any dead key before it applied. Looked at,\n"
     "    // and left for ImGui. A dead key itself queues WM_DEADCHAR, and types nothing.\n"
     "    char text[8] = {};\n"
     "    MSG  queued;\n"
     "    if (down && (::PeekMessageW(&queued, hwnd, WM_CHAR, WM_CHAR, PM_NOREMOVE) ||\n"
     "                 ::PeekMessageW(&queued, hwnd, WM_SYSCHAR, WM_SYSCHAR, PM_NOREMOVE)))\n"
     "    {\n"
     "        const wchar_t wide = (wchar_t)queued.wParam;\n"
     "        ::WideCharToMultiByte(CP_UTF8, 0, &wide, 1, text, sizeof(text) - 1, nullptr, nullptr);\n"
     "    }\n"),

    ("        feed_key(msg, wp, lp);\n",
     "        feed_key(hwnd, msg, wp, lp);\n"),
])
