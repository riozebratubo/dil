// Step 6 of docs/GRAPHICS.md: the chart once more, drawn by C++ through
// dil::Painter -- a painter's everyday calls, in the item's own dp.
#include "chartview.h"

#include <string>

void ChartView::setValues(const std::vector<double>& values)
{
    values_ = values;
    update();   // a change made from C++: ask for a frame
}

void ChartView::paint(dil::Painter& p)
{
    const float left = 30, top = 8;
    const float w = p.width() - left - 10;
    const float h = p.height() - top - 22;
    const std::vector<double>& v = values_;
    const size_t n = v.size();
    if (n < 2)
        return;

    auto X = [&](size_t i) { return left + w * (float)i / (float)(n - 1); };
    auto Y = [&](double value) { return top + h - (float)(value / maxValue()) * h; };

    // Grid: cosmetic lines (width 0 is one device pixel), and labels.
    dil::Pen grid;
    grid.color = dil::Color::rgba(58, 53, 72, 255);
    grid.width = 0;
    p.setFont("", 11);
    for (int k = 0; k <= 4; ++k)
    {
        const float gy = top + h * k / 4.0f;
        p.setPen(grid);
        p.drawLine(left, gy, left + w, gy);
        p.setPen(dil::Color::rgba(143, 136, 163, 255));
        p.drawText(0, gy - 8, left - 6, 16, dil::AlignRight | dil::AlignVCenter,
                   std::to_string((int)(maxValue() * (4 - k) / 4)));
    }

    // The area under the line: filled, not stroked.
    dil::PainterPath area;
    area.moveTo(X(0), top + h);
    for (size_t i = 0; i < n; ++i)
        area.lineTo(X(i), Y(v[i]));
    area.lineTo(X(n - 1), top + h);
    area.closeSubpath();
    p.fillPath(area, dil::Color::rgba(165, 140, 255, 70));

    // The line, as cubics through the points: smoother than step 3's polyline.
    dil::PainterPath curve;
    curve.moveTo(X(0), Y(v[0]));
    for (size_t i = 1; i < n; ++i)
    {
        const float mx = (X(i - 1) + X(i)) / 2.0f;
        curve.cubicTo(mx, Y(v[i - 1]), mx, Y(v[i]), X(i), Y(v[i]));
    }
    dil::Pen pen;
    pen.color = lineColor();
    pen.width = 3;
    pen.cap   = dil::Cap::Round;
    pen.join  = dil::Join::Round;
    p.strokePath(curve, pen);

    // The dots: brush and pen, the picked one larger.
    for (size_t i = 0; i < n; ++i)
    {
        const bool on = (int)i == picked();
        p.setPen(dil::Pen::noPen());
        p.setBrush(on ? dil::Color::rgba(240, 192, 90, 255) : lineColor());
        p.drawEllipse(X(i), Y(v[i]), on ? 7.0f : 4.0f, on ? 7.0f : 4.0f);
    }
}
