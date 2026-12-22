# v6 stage 5: the touch selection code named locals x and y, which hide Item::x
# and Item::y.
#
#   python tests/runtime-input/stage5_touch_names.py
from patchlib import patch

patch('dil/runtime/dil_textinput.cpp', [
    ("    const float x   = text_left() + x_of(display_pos(pos));\n"
     "    if (x < frame.x - 1.0f || x > frame.x + frame.w + 1.0f)\n"
     "        return Rect{};   // scrolled out of the field\n"
     "    const float r = handle_r();\n"
     "    const float y = frame.y + font::line_height(px_);\n"
     "    if (grips_ == Grips::Cursor)\n"
     "        return Rect{ x - r, y, r * 2.0f, r * 2.414f };\n",
     "    const float hx  = text_left() + x_of(display_pos(pos));\n"
     "    if (hx < frame.x - 1.0f || hx > frame.x + frame.w + 1.0f)\n"
     "        return Rect{};   // scrolled out of the field\n"
     "    const float r  = handle_r();\n"
     "    const float hy = frame.y + font::line_height(px_);\n"
     "    if (grips_ == Grips::Cursor)\n"
     "        return Rect{ hx - r, hy, r * 2.0f, r * 2.414f };\n"),
    ("    return which == 0 ? Rect{ x - r * 2.0f, y, r * 2.0f, r * 2.0f } : Rect{ x, y, r * 2.0f, r * 2.0f };\n",
     "    return which == 0 ? Rect{ hx - r * 2.0f, hy, r * 2.0f, r * 2.0f } : Rect{ hx, hy, r * 2.0f, r * 2.0f };\n"),

    ("    float       y      = frame.y - h - px * 0.6f;\n"
     "    if (known && y < bounds_.y)\n"
     "        y = frame.y + font::line_height(px_) + handle_r() * 2.6f;\n"
     "    float x = centre - total * 0.5f;\n"
     "    if (known)\n"
     "    {\n"
     "        if (x + total > bounds_.x + bounds_.w)\n"
     "            x = bounds_.x + bounds_.w - total;\n"
     "        if (x < bounds_.x)\n"
     "            x = bounds_.x;\n"
     "    }\n"
     "    for (int i = 0; i < n; ++i)\n"
     "    {\n"
     "        out.push_back({ acts[i], Rect{ x, y, widths[i], h } });\n"
     "        x += widths[i];\n"
     "    }\n",
     "    float       my     = frame.y - h - px * 0.6f;\n"
     "    if (known && my < bounds_.y)\n"
     "        my = frame.y + font::line_height(px_) + handle_r() * 2.6f;\n"
     "    float mx = centre - total * 0.5f;\n"
     "    if (known)\n"
     "    {\n"
     "        if (mx + total > bounds_.x + bounds_.w)\n"
     "            mx = bounds_.x + bounds_.w - total;\n"
     "        if (mx < bounds_.x)\n"
     "            mx = bounds_.x;\n"
     "    }\n"
     "    for (int i = 0; i < n; ++i)\n"
     "    {\n"
     "        out.push_back({ acts[i], Rect{ mx, my, widths[i], h } });\n"
     "        mx += widths[i];\n"
     "    }\n"),

    ("            const float x  = h.x + r;\n"
     "            const float cy = h.y + r * 1.414f;\n"
     "            c.dl->AddCircleFilled(ImVec2(x, cy), r, hc, 24);\n"
     "            c.dl->AddTriangleFilled(ImVec2(x, h.y), ImVec2(x - r * 0.707f, cy - r * 0.707f),\n"
     "                                    ImVec2(x + r * 0.707f, cy - r * 0.707f), hc);\n",
     "            const float cx = h.x + r;\n"
     "            const float cy = h.y + r * 1.414f;\n"
     "            c.dl->AddCircleFilled(ImVec2(cx, cy), r, hc, 24);\n"
     "            c.dl->AddTriangleFilled(ImVec2(cx, h.y), ImVec2(cx - r * 0.707f, cy - r * 0.707f),\n"
     "                                    ImVec2(cx + r * 0.707f, cy - r * 0.707f), hc);\n"),
])
