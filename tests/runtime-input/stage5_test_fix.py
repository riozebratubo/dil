# v6 stage 5: the text test read each key's result a frame too late, and the
# runtime had four names shadowing Item::x and Item::y and a double to float.
#
#   python tests/runtime-input/stage5_test_fix.py
from patchlib import patch, patch_all

patch('tests/runtime-input/text-test.cpp', [
    ("bool accepted(uint32_t serial)\n"
     "{\n"
     "    for (const dil::input::KeyResult& r : dil::input::key_results())\n"
     "        if (r.serial == serial)\n"
     "            return r.accepted;\n"
     "    return false;\n"
     "}\n\n", ""),
    ("    uint32_t s = w.key(root, Key_Left);\n    check(accepted(s) && t.cursor_position() == 4, \"typing: left\");\n",
     "    bool s = w.key(root, Key_Left);\n    check(s && t.cursor_position() == 4, \"typing: left\");\n"),
    ("    check(!accepted(s), \"typing: left at the start is not taken, and goes on\");\n",
     "    check(!s, \"typing: left at the start is not taken, and goes on\");\n"),
    ("    check(!accepted(s), \"typing: tab goes on to the tab chain\");\n",
     "    check(!s, \"typing: tab goes on to the tab chain\");\n"),
    ("    check(accepts == before + 1 && !accepted(s), \"typing: return accepts, and goes on\");\n",
     "    check(accepts == before + 1 && !s, \"typing: return accepts, and goes on\");\n"),
])

patch('dil/runtime/dil_textinput.cpp', [
    ("int TextInput::position_at(float x) const\n", "int TextInput::position_at(float at) const\n"),
    ("    const float local = x - (text_left() - frame.x);\n", "    const float local = at - (text_left() - frame.x);\n"),
    ("    return scale_ > 1.0f ? floor(scale_ + 0.5f) : 1.0f;\n", "    return scale_ > 1.0f ? (float)floor(scale_ + 0.5f) : 1.0f;\n"),
    ("void TextInput::place(const Ctx& c, float x)\n", "void TextInput::place(const Ctx& c, float at)\n"),
    ("    const int  pos   = position_at(x - frame.x);\n", "    const int  pos   = position_at(at - frame.x);\n"),
    ("                       fabs(x - last_tap_x_) < drag_threshold(c) * 2.0f;\n", "                       fabs(at - last_tap_x_) < drag_threshold(c) * 2.0f;\n"),
    ("        last_tap_x_ = x;\n", "        last_tap_x_ = at;\n"),
    ("        const float y    = top + lh - cursor_px();\n        c.dl->AddLine(ImVec2(left + x_of(from), y), ImVec2(left + x_of(to), y), color.im(),\n",
     "        const float under = top + lh - cursor_px();\n        c.dl->AddLine(ImVec2(left + x_of(from), under), ImVec2(left + x_of(to), under), color.im(),\n"),
    ("        const float x = left + x_of(display_pos(buf_.cursor()));\n        c.dl->AddRectFilled(ImVec2(x, top), ImVec2(x + cursor_px(), top + lh), color.im());\n",
     "        const float at = left + x_of(display_pos(buf_.cursor()));\n        c.dl->AddRectFilled(ImVec2(at, top), ImVec2(at + cursor_px(), top + lh), color.im());\n"),
])

patch('dil/runtime/dil_text_edit.h', [
    ("    // The position nearest `x`, in px from the item's left edge.\n    int position_at(float x) const;\n",
     "    // The position nearest `at`, in px from the item's left edge.\n    int position_at(float at) const;\n"),
    ("    void place(const Ctx& c, float x);\n", "    void place(const Ctx& c, float at);\n"),
])
