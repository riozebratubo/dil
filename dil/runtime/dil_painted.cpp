// DIL - PaintedItem and Painter. See dil_painted.h.
#include "dil/runtime/dil_painted.h"

#include <math.h>

namespace dil {

//-----------------------------------------------------------------------------
// PainterPath
//-----------------------------------------------------------------------------

void PainterPath::moveTo(float x, float y)
{
    // Two in a row are one: the first began nothing.
    if (!ops_.empty() && ops_.back().op == Op::Move)
        ops_.back() = { Op::Move, { x, y } };
    else
        ops_.push_back({ Op::Move, { x, y } });
    cur_ = Vec2(x, y);
}

// Drawing on from a closed contour starts a new one where the pen is -- the
// closed one's start -- as the HTML canvas does. Added to
// the closed one, a lineTo after closePath() bent the shape's closing edge
// round to the new point instead of drawing a line out from the start.
void PainterPath::reopen()
{
    if (!ops_.empty() && (ops_.back().op == Op::Close || ops_.back().op == Op::Ellipse))
        ops_.push_back({ Op::Move, { cur_.x, cur_.y } });
}

void PainterPath::lineTo(float x, float y)
{
    // A path starts a contour at the origin when nothing did.
    if (ops_.empty())
        moveTo(0.0f, 0.0f);
    reopen();
    ops_.push_back({ Op::Line, { x, y } });
    cur_ = Vec2(x, y);
}

void PainterPath::quadTo(float cx, float cy, float x, float y)
{
    if (ops_.empty())
        moveTo(0.0f, 0.0f);
    reopen();
    ops_.push_back({ Op::Quad, { cx, cy, x, y } });
    cur_ = Vec2(x, y);
}

void PainterPath::cubicTo(float c1x, float c1y, float c2x, float c2y, float x, float y)
{
    if (ops_.empty())
        moveTo(0.0f, 0.0f);
    reopen();
    ops_.push_back({ Op::Cubic, { c1x, c1y, c2x, c2y, x, y } });
    cur_ = Vec2(x, y);
}

void PainterPath::closeSubpath()
{
    if (ops_.empty() || ops_.back().op == Op::Close)
        return;
    ops_.push_back({ Op::Close, {} });
    // Back where the contour began.
    for (size_t i = ops_.size(); i-- > 0;)
        if (ops_[i].op == Op::Move)
        {
            cur_ = Vec2(ops_[i].v[0], ops_[i].v[1]);
            break;
        }
}

void PainterPath::addRect(float x, float y, float w, float h)
{
    moveTo(x, y);
    lineTo(x + w, y);
    lineTo(x + w, y + h);
    lineTo(x, y + h);
    closeSubpath();
}

void PainterPath::addEllipse(float cx, float cy, float rx, float ry)
{
    ops_.push_back({ Op::Ellipse, { cx, cy, rx, ry } });
    cur_ = Vec2(cx + rx, cy);
}

//-----------------------------------------------------------------------------
// Painter
//-----------------------------------------------------------------------------

Painter::Painter(const Ctx& c, Rect frame)
    : dl_(*c.dl)
    , frame_(frame)
    , s_(c.scale > 0.0f ? c.scale : 1.0f)
    , hair_(c.px > 0.0f ? c.px : 1.0f)
{
    // The item's own box, as its texture is.
    dl_.push_clip(frame.tl(), frame.br());
}

Painter::~Painter()
{
    // Whatever save()s were never restored, and then the item's own clip.
    while (!stack_.empty())
        restore();
    for (int i = 0; i < st_.clips; ++i)
        dl_.pop_clip();
    dl_.pop_clip();
}

float Painter::width() const  { return frame_.w / s_; }
float Painter::height() const { return frame_.h / s_; }

Vec2 Painter::map(float x, float y) const
{
    return Vec2(frame_.x + (x + st_.offset.x) * s_, frame_.y + (y + st_.offset.y) * s_);
}

uint32_t Painter::col(Color c) const
{
    if (st_.opacity >= 1.0f)
        return c.u32();
    const float o = st_.opacity > 0.0f ? st_.opacity : 0.0f;
    const uint32_t a = (uint32_t)((float)(c.u32() >> 24) * o + 0.5f);
    return (c.u32() & 0x00FFFFFFu) | (a << 24);
}

void Painter::save()
{
    stack_.push_back(st_);
    st_.clips = 0;   // the clips this new state pushes, which restore() pops
}

void Painter::restore()
{
    if (stack_.empty())
        return;
    for (int i = 0; i < st_.clips; ++i)
        dl_.pop_clip();
    st_ = stack_.back();
    stack_.pop_back();
}

void Painter::translate(float dx, float dy)
{
    st_.offset.x += dx;
    st_.offset.y += dy;
}

void Painter::setClipRect(float x, float y, float w, float h)
{
    dl_.push_clip(map(x, y), map(x + w, y + h), true);
    ++st_.clips;
}

/* fonts */

void Painter::setFont(const std::string& family, float pixelSize, int weight, bool italic)
{
    st_.family  = family;
    st_.font_px = pixelSize;
    st_.weight  = weight;
    st_.italic  = italic;
}

float Painter::font_size_px() const
{
    // An app-written size, as a Text in the app's own files is sized.
    if (st_.font_px > 0.0f)
        return st_.font_px * s_;
    return font::text_px(0.0f, true);
}

font::Face* Painter::face() const
{
    const char* fam = font::text_family(st_.family, true);
    return font::select(fam, st_.weight, st_.italic).face;
}

float Painter::fontAscent() const
{
    const float px = font_size_px();
    return floorf(font::ascent(face(), px) + 0.5f) / s_;
}

float Painter::fontDescent() const
{
    return -font::descent(face(), font_size_px()) / s_;
}

float Painter::fontHeight() const
{
    return font::line_height(face(), font_size_px()) / s_;
}

float Painter::textWidth(const std::string& text) const
{
    if (text.empty())
        return 0.0f;
    const char* fam = font::text_family(st_.family, true);
    const font::Selected sel = font::select(fam, st_.weight, st_.italic);
    font::Style st;
    st.face        = sel.face;
    st.px          = font_size_px();
    st.fake_bold   = sel.fake_bold;
    st.fake_italic = sel.fake_italic;
    font::Layout lay;
    font::lay_out(lay, st, text.data(), text.data() + text.size(), 0.0f, font::Wrap::None, 0,
                  font::Elide::None);
    return lay.w / s_;
}

void Painter::drawText(float x, float y, const std::string& text)
{
    if (text.empty() || st_.pen.none)
        return;
    const char* fam = font::text_family(st_.family, true);
    const font::Selected sel = font::select(fam, st_.weight, st_.italic);
    if (!sel.face)
        return;
    font::Style st;
    st.face        = sel.face;
    st.px          = font_size_px();
    st.fake_bold   = sel.fake_bold;
    st.fake_italic = sel.fake_italic;
    font::Layout lay;
    const char* b = text.data();
    const char* e = b + text.size();
    font::lay_out(lay, st, b, e, 0.0f, font::Wrap::None, 0, font::Elide::None);

    // The glyphs sit at the line's top plus the rounded ascent (dil_font.cpp),
    // so the top is the baseline less that.
    const Vec2 base = map(x, y);
    const float asc = floorf(font::ascent(sel.face, st.px) + 0.5f);
    font::Span one;
    one.from = 0;
    one.to   = text.size();
    font::draw(&dl_, st, lay, b, &one, 1, Vec2(base.x, base.y - asc), col(st_.pen.color));
}

void Painter::drawText(float x, float y, float w, float h, int flags, const std::string& text)
{
    if (text.empty())
        return;
    const float tw = textWidth(text);
    const float asc = fontAscent();
    const float lh  = asc + fontDescent();

    float tx = x;
    if (flags & AlignRight)        tx = x + w - tw;
    else if (flags & AlignHCenter) tx = x + (w - tw) * 0.5f;

    float top = y;
    if (flags & AlignBottom)       top = y + h - lh;
    else if (flags & AlignVCenter) top = y + (h - lh) * 0.5f;

    drawText(tx, top + asc, text);
}

/* shapes */

void Painter::build(const PainterPath& path, Path& out) const
{
    // Flattened in device pixels, at the Shape's tolerance.
    out.clear();
    for (const PainterPath::Step& st : path.steps())
    {
        const float* v = st.v;
        switch (st.op)
        {
        case PainterPath::Op::Move:  out.move_to(map(v[0], v[1])); break;
        case PainterPath::Op::Line:  out.line_to(map(v[0], v[1])); break;
        case PainterPath::Op::Quad:  out.quad_to(map(v[0], v[1]), map(v[2], v[3])); break;
        case PainterPath::Op::Cubic:
            out.cubic_to(map(v[0], v[1]), map(v[2], v[3]), map(v[4], v[5]));
            break;
        case PainterPath::Op::Close: out.close(); break;
        case PainterPath::Op::Ellipse:
        {
            // Four cubics, for an ellipse.
            const float k  = 0.5522847498f;
            const float cx = v[0], cy = v[1], rx = v[2], ry = v[3];
            out.move_to(map(cx + rx, cy));
            out.cubic_to(map(cx + rx, cy + ry * k), map(cx + rx * k, cy + ry), map(cx, cy + ry));
            out.cubic_to(map(cx - rx * k, cy + ry), map(cx - rx, cy + ry * k), map(cx - rx, cy));
            out.cubic_to(map(cx - rx, cy - ry * k), map(cx - rx * k, cy - ry), map(cx, cy - ry));
            out.cubic_to(map(cx + rx * k, cy - ry), map(cx + rx, cy - ry * k), map(cx + rx, cy));
            out.close();
            break;
        }
        }
    }
}

void Painter::stroke(const Path& p, const Pen& pen)
{
    if (pen.none || p.empty())
        return;
    StrokeStyle ss;
    // A width of 0 is a cosmetic pen: one pixel, whatever the scale.
    ss.width = pen.width > 0.0f ? pen.width * s_ : hair_;
    ss.cap   = pen.cap;
    ss.join  = pen.join;
    stroke_path(dl_, p, col(pen.color), ss);
}

void Painter::drawPath(const PainterPath& path)
{
    Path p;
    build(path, p);
    if (!st_.no_brush)
        fill_path(dl_, p, col(st_.brush), FillRule::OddEven);   // a path's default
    stroke(p, st_.pen);
}

void Painter::fillPath(const PainterPath& path, Color c)
{
    Path p;
    build(path, p);
    fill_path(dl_, p, col(c), FillRule::OddEven);
}

void Painter::strokePath(const PainterPath& path, const Pen& pen)
{
    Path p;
    build(path, p);
    stroke(p, pen);
}

void Painter::drawLine(float x1, float y1, float x2, float y2)
{
    if (st_.pen.none)
        return;
    Path p;
    p.move_to(map(x1, y1));
    p.line_to(map(x2, y2));
    stroke(p, st_.pen);
}

void Painter::drawPolyline(const Vec2* pts, int count)
{
    if (st_.pen.none || !pts || count < 2)
        return;
    Path p;
    p.move_to(map(pts[0].x, pts[0].y));
    for (int i = 1; i < count; ++i)
        p.line_to(map(pts[i].x, pts[i].y));
    stroke(p, st_.pen);
}

// A rectangle of negative width or height is the same rectangle the other way
// round, whichever corner it was given from.
static void normalize(float& x, float& y, float& w, float& h)
{
    if (w < 0.0f)
    {
        x += w;
        w = -w;
    }
    if (h < 0.0f)
    {
        y += h;
        h = -h;
    }
}

void Painter::drawRect(float x, float y, float w, float h)
{
    normalize(x, y, w, h);
    PainterPath pp;
    pp.addRect(x, y, w, h);
    drawPath(pp);
}

void Painter::fillRect(float x, float y, float w, float h, Color c)
{
    normalize(x, y, w, h);
    dl_.add_rect_filled(map(x, y), map(x + w, y + h), col(c));
}

void Painter::drawEllipse(float cx, float cy, float rx, float ry)
{
    PainterPath pp;
    pp.addEllipse(cx, cy, rx, ry);
    drawPath(pp);
}

//-----------------------------------------------------------------------------
// PaintedItem
//-----------------------------------------------------------------------------

// The app's C++ draws it, from state of its own: watched (P1), and drawn again
// when update() says so -- which calls paint() only
// after update() (or a new size) and shows its last picture otherwise. It
// answered "changed" every frame before: a profile graph was painted afresh,
// and every recording above it made again, on each frame a menu opened over
// it (5 ms a frame, an app 2026-10-20). A new size, scale or written
// property moves the stamps as for any item.
PaintedItem::PaintedItem() { watch_paint(); }

uint64_t PaintedItem::paint_sig() const { return paint_mix(0x9A1B7EDu, revision_); }
PaintedItem::~PaintedItem() = default;

void PaintedItem::update()
{
    ++revision_;
    repaint(this);
    want_next_frame();
}

void PaintedItem::paint(const Ctx& c)
{
    if (!visible || !c.dl || frame.w <= 0.0f || frame.h <= 0.0f)
        return;
    if (fill_color.opaque())
        c.dl->add_rect_filled(frame.tl(), frame.br(), fill_color.u32());
    Painter p(c, frame);
    paint(p);
}

void PaintedItem::dil_signal_(std::function<void()> f)
{
    if (in_frame())
    {
        f();
        want_next_frame();
        return;
    }
    struct Raised
    {
        std::weak_ptr<char>   alive;
        std::function<void()> f;
    };
    defer_to_frame(
        [](void* v) {
            std::unique_ptr<Raised> r(static_cast<Raised*>(v));
            if (r->alive.lock())
                r->f();
        },
        new Raised{ alive_, std::move(f) });
}

Size PaintedItem::measure_content(const Ctx&, Constraints)
{
    // Its implicit size: nothing. A screen gives it one.
    return Size{};
}

} // namespace dil
