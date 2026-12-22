// DIL - PaintedItem and Painter: an element that C++ draws.
//
// A painted item and its painter: a class of the app's own,
// declared to dilc in a .dil file, that draws itself imperatively --
//
//     // ui/graphs.dil
//     native element LogDrawer : PaintedItem class "LogDrawer" header "logdrawer.h" {
//         property bool showRor: false
//         property real zoom: 1
//         signal imageSaved()
//         function saveToImage(path: string)
//     }
//
//     // logdrawer.h
//     #include "graphs.dil.h"                  // ui::LogDrawerBase, generated
//     class LogDrawer : public ui::LogDrawerBase {
//     public:
//         void paint(dil::Painter& p) override;
//         void saveToImage(const std::string& path) override;
//     };
//
//     // a screen
//     LogDrawer { anchors.fill: parent; showRor: settings.ror; onImageSaved: toast.show("saved") }
//
// dilc writes the base class: each property's storage, a setter that repaints
// when the value changes (`set_showRor`), a getter (`showRor()`), a callback
// per signal (`on_imageSaved`, raised with `emit_imageSaved()`), and the
// functions as pure virtuals. The properties bind like any element's.
//
// The Painter works in dp, in the item's own coordinates -- (0, 0) its top
// left corner, width() and height() its size -- as the painter works in logical
// pixels; it scales to device pixels as it draws. Its
// state is: a pen (colour, width, cap, join -- a width of 0 is a
// cosmetic one-pixel line), a brush (a colour, or none), a font, opacity, a
// clip rectangle and a translation, all saved and restored in a stack.
//
// Curves are flattened and stroked by dil/render/dil_path.cpp, anti-aliased as
// a Shape's are; text is drawn with DIL's glyph atlas. Nothing is cached: an
// item paints on every frame the screen draws, and update() asks for one.
//
// Its own translation unit: an app that declares no native element links none
// of this.
#pragma once

#include "dil/render/dil_font.h"
#include "dil/render/dil_path.h"
#include "dil/runtime/dil.h"

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace dil {

// A path, in dp: contours of lines and curves.
class PainterPath
{
public:
    void moveTo(float x, float y);
    void lineTo(float x, float y);
    void quadTo(float cx, float cy, float x, float y);
    void cubicTo(float c1x, float c1y, float c2x, float c2y, float x, float y);
    void closeSubpath();
    // A rectangle and an ellipse, each a closed contour of its own.
    void addRect(float x, float y, float w, float h);
    void addEllipse(float cx, float cy, float rx, float ry);

    Vec2 currentPosition() const { return cur_; }
    bool isEmpty() const { return ops_.empty(); }
    void clear()
    {
        ops_.clear();
        cur_ = Vec2();
    }

    // The ops, for the Painter.
    enum class Op : uint8_t { Move, Line, Quad, Cubic, Close, Ellipse };
    struct Step
    {
        Op    op;
        float v[6];
    };
    const std::vector<Step>& steps() const { return ops_; }

private:
    void reopen();

    std::vector<Step> ops_;
    Vec2              cur_{};
};

struct Pen
{
    Color color = Color::rgba(0, 0, 0, 255);
    float width = 1.0f;          // dp; 0 draws one device pixel, whatever the scale
    Cap   cap   = Cap::Square;   // the default
    Join  join  = Join::Bevel;
    bool  none  = false;         // no pen

    static Pen noPen()
    {
        Pen p;
        p.none = true;
        return p;
    }
};

// Alignment flags, for drawText in a rectangle.
enum TextAlign
{
    AlignLeft    = 0x0001,
    AlignRight   = 0x0002,
    AlignHCenter = 0x0004,
    AlignTop     = 0x0020,
    AlignBottom  = 0x0040,
    AlignVCenter = 0x0080,
    AlignCenter  = AlignHCenter | AlignVCenter,
};

class Painter
{
public:
    // Paints into this frame's draw list, over `frame` (device px), clipped to it.
    Painter(const Ctx& c, Rect frame);
    ~Painter();

    float width() const;    // dp
    float height() const;   // dp

    /* state */
    void  setPen(const Pen& p) { st_.pen = p; }
    void  setPen(Color c)
    {
        st_.pen       = Pen();
        st_.pen.color = c;
    }
    void  setNoPen() { st_.pen.none = true; }
    const Pen& pen() const { return st_.pen; }

    void  setBrush(Color c)
    {
        st_.brush    = c;
        st_.no_brush = false;
    }
    void  setNoBrush() { st_.no_brush = true; }
    bool  hasBrush() const { return !st_.no_brush; }
    Color brush() const { return st_.brush; }

    // A family ("" is the app font, else the default face), a size in dp, a
    // weight (400 normal, 700 bold) and a slant.
    void setFont(const std::string& family, float pixelSize, int weight = 400, bool italic = false);
    // The metrics of the current font, in dp.
    float fontAscent() const;
    float fontDescent() const;   // positive
    float fontHeight() const;
    float textWidth(const std::string& text) const;

    void  setOpacity(float o) { st_.opacity = o; }
    float opacity() const { return st_.opacity; }

    void save();
    void restore();
    void translate(float dx, float dy);
    // Clips everything after it to this rectangle (dp, current coordinates),
    // within whatever clip is already set, until restore().
    void setClipRect(float x, float y, float w, float h);

    /* drawing */
    // Filled with the brush, then outlined with the pen.
    void drawPath(const PainterPath& path);
    void fillPath(const PainterPath& path, Color c);
    void strokePath(const PainterPath& path, const Pen& pen);
    void drawLine(float x1, float y1, float x2, float y2);
    void drawPolyline(const Vec2* pts, int count);
    void drawRect(float x, float y, float w, float h);
    void fillRect(float x, float y, float w, float h, Color c);
    void drawEllipse(float cx, float cy, float rx, float ry);

    // At a baseline point, drawText at a point.
    void drawText(float x, float y, const std::string& text);
    // In a rectangle, placed by the alignment flags; one line.
    void drawText(float x, float y, float w, float h, int flags, const std::string& text);

private:
    struct State
    {
        Pen   pen;
        Color brush    = Color::rgba(0, 0, 0, 255);
        bool  no_brush = true;   // a painter starts with no brush
        float opacity  = 1.0f;
        Vec2  offset{};          // translate(), dp
        std::string family;
        float font_px  = 0.0f;   // dp; 0 = the default size
        int   weight   = 400;
        bool  italic   = false;
        int   clips    = 0;      // clip rectangles this state pushed
    };

    Vec2     map(float x, float y) const;      // dp -> device px
    uint32_t col(Color c) const;               // with the opacity folded in
    font::Face* face() const;
    float       font_size_px() const;
    void        build(const PainterPath& path, Path& out) const;
    void        stroke(const Path& p, const Pen& pen);

    DrawList&          dl_;
    Rect               frame_;
    float              s_;        // device px per dp
    float              hair_;     // one device pixel, in draw-list units
    State              st_;
    std::vector<State> stack_;
};

class PaintedItem : public Item
{
public:
    PaintedItem();
    ~PaintedItem() override;
    uint64_t paint_sig() const override;

    // The app's drawing, in the item's own dp coordinates.
    virtual void paint(Painter& p) = 0;

    // Asks for a frame, so a change made from C++ -- new data in, say --
    // is drawn. The setters dilc writes call it on a change.
    void update();

    // fillColor: painted under paint(), transparent unless set.
    Color fill_color = Color::rgba(0, 0, 0, 0);

    // Item's: builds a Painter over this frame's draw list and calls paint().
    void paint(const Ctx& c) override;

protected:
    Size measure_content(const Ctx& c, Constraints con) override;

    // What a generated emit_<signal>() does. A DIL handler runs inside a
    // frame, as a global's signal does: emitted during one -- from a handler
    // that called the class -- the handlers run now, as a direct
    // connections do; emitted between frames, at the start of the next one,
    // and not at all if the item is gone by then. Frame thread only.
    void dil_signal_(std::function<void()> f);

private:
    std::shared_ptr<char> alive_ = std::make_shared<char>('\0');
    uint64_t              revision_ = 0;   // moved by update(): paint_sig()
};

} // namespace dil
