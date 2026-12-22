# v5 stage 1: locals in dil.cpp named x and y now hide Item::x and Item::y,
# which MSVC's /W4 reports (C4458) in the preview build. Renamed.
import sys
sys.path.insert(0, 'tests/runtime-layout')
from patchlib import patch

patch('dil/runtime/dil.cpp', [
('''    float x = frame.x;
    if (!wrap && h_align != Align::Start && h_align != Align::Stretch)
    {
        const float tw = font->CalcTextSizeA(px, FLT_MAX, 0.0f,
                                             text.c_str(), text.c_str() + text.size()).x;
        if (h_align == Align::Center) x += (frame.w - tw) * 0.5f;
        else                          x += frame.w - tw;
    }

    c.dl->AddText(font, px, ImVec2(x, frame.y), color.im(),''',
'''    float left = frame.x;
    if (!wrap && h_align != Align::Start && h_align != Align::Stretch)
    {
        const float tw = font->CalcTextSizeA(px, FLT_MAX, 0.0f,
                                             text.c_str(), text.c_str() + text.size()).x;
        if (h_align == Align::Center) left += (frame.w - tw) * 0.5f;
        else                          left += frame.w - tw;
    }

    c.dl->AddText(font, px, ImVec2(left, frame.y), color.im(),'''),
('''    float x = padding;
    for (int i = 0; i < ncols; ++i)
    {
        cols_[(size_t)i].pos  = x;
        cols_[(size_t)i].size = width[(size_t)i];
        x += width[(size_t)i] + gap_x;
    }
    content_w_ = x - gap_x + padding;''',
'''    float at_x = padding;
    for (int i = 0; i < ncols; ++i)
    {
        cols_[(size_t)i].pos  = at_x;
        cols_[(size_t)i].size = width[(size_t)i];
        at_x += width[(size_t)i] + gap_x;
    }
    content_w_ = at_x - gap_x + padding;'''),
('''    float y = padding;
    for (Track& t : rows_)
    {
        t.pos = y;
        y += t.size + gap_y;
    }
    content_h_ = y - gap_y + padding;''',
'''    float at_y = padding;
    for (Track& t : rows_)
    {
        t.pos = at_y;
        at_y += t.size + gap_y;
    }
    content_h_ = at_y - gap_y + padding;'''),
])
