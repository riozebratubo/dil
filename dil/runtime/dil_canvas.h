#pragma once

// Canvas -- Context2D (grown to all of it in the graphics work
// G7), retained: what a context draws stays drawn until it is
// cleared, and onPaint runs when the Canvas first shows, when it changes size,
// and when requestPaint() asks -- not every frame.
//
//     Canvas {
//         id: canvas
//         anchors.fill: parent
//         onPaint: {
//             let ctx = getContext("2d")
//             ctx.reset()
//             ctx.fillStyle = ctx.createLinearGradient(0, 0, width, 0)
//             ctx.fillStyle.addColorStop(0, "red")      // or keep the gradient in a let
//             ctx.fillRect(0, 0, width, height)
//             ctx.strokeStyle = "#7a5af0"
//             ctx.setLineDash([4, 2])
//             ctx.beginPath()
//             ctx.arc(width / 2, height / 2, 40, 0, Math.PI * 2)
//             ctx.stroke()
//         }
//     }
//
// What a context draws is kept as a list of operations, each with the state
// it was drawn under -- transform, clip, alpha, composite mode, shadow,
// style -- and each one's triangles recorded the first time they are made, so
// a Canvas that is not repainted costs a copy a frame. The Canvas draws into a
// layer of its own: clearRect and putImageData replace its pixels (the Copy
// blend mode), and the composite modes that read what is under them blend with
// it rather than with the screen. Coordinates are the Canvas's own dp, as a
// a Canvas's are its logical pixels.
//
// A context is a value -- `let ctx = getContext("2d")` copies it -- whose
// fields mirror the Canvas's own state: every call writes them to the Canvas
// first and reads back what it changed (save/restore, reset), so the state
// carries from one onPaint to the next. getContext() is free
// inside onPaint; anywhere else it is `canvas.getContext("2d")`, and what is
// drawn there is kept and shown at the next frame.
//
// Its own translation unit: an app with no Canvas links none of it, and the
// pieces only some screens call -- pixels in and out, PNG encoding -- are
// reached only from what dilc writes for them.

#include "dil/render/dil_draw.h"
#include "dil/render/dil_gradient.h"
#include "dil/render/dil_path.h"
#include "dil/runtime/dil_painted.h"

#include <memory>
#include <string>
#include <vector>

namespace dil {

class Canvas;
class Image;

// A gradient a context made (createLinearGradient and the other two), to be a
// style. A handle: copies share the stops, so addColorStop() on a copy -- the
// one in `let g = ...` -- is seen by the style it was given to.
class CanvasGradient
{
public:
    struct Data
    {
        GradientKind kind = GradientKind::Linear;
        float        x0 = 0, y0 = 0, r0 = 0, x1 = 0, y1 = 0, r1 = 0;
        float        angle = 0;   // conical, degrees
        std::vector<GradientStop> stops;
        Mat2D        xf;          // the transform it was made under
    };

    void addColorStop(float offset, Color c);
    void addColorStop(float offset, const std::string& c);

    std::shared_ptr<Data> d;
};

// A picture repeated (createPattern), to be a style. `repeat`: Context2D's
// "repeat", "repeat-x", "repeat-y" and "no-repeat".
class CanvasPattern
{
public:
    std::string source;
    Image*      image  = nullptr;
    bool        rep_x  = true, rep_y = true;
    Mat2D       xf;
};

// fillStyle and strokeStyle: a colour, a gradient or a pattern. A string is a
// colour in Context2D's spelling -- a name, #rgb, #rrggbb, #aarrggbb,
// rgb(), rgba(), hsl(), hsla().
class CanvasStyle
{
public:
    enum class Kind : uint8_t { Color, Gradient, Pattern };

    CanvasStyle() = default;
    // Implicit, as dilc writes `const dil::CanvasStyle v = <value>;`.
    CanvasStyle(Color c) : color(c) {}
    CanvasStyle(const std::string& s) { *this = s; }
    CanvasStyle(const char* s) { *this = s; }
    CanvasStyle(const CanvasGradient& g) { *this = g; }
    CanvasStyle(const CanvasPattern& p) { *this = p; }

    CanvasStyle& operator=(Color c);
    CanvasStyle& operator=(const std::string& s);
    CanvasStyle& operator=(const char* s) { return *this = std::string(s ? s : ""); }
    CanvasStyle& operator=(const CanvasGradient& g);
    CanvasStyle& operator=(const CanvasPattern& p);

    // addColorStop on the gradient this style holds, as `ctx.fillStyle.addColorStop()`.
    void addColorStop(float offset, Color c);
    void addColorStop(float offset, const std::string& c);

    Kind           kind  = Kind::Color;
    Color          color = Color::rgba(0, 0, 0, 255);
    CanvasGradient gradient;
    CanvasPattern  pattern;
};

// getImageData's answer, and what putImageData takes: straight RGBA, a channel
// an int 0..255, rows top to bottom -- Context2D's ImageData and its `data`.
struct CanvasImageData
{
    int              width  = 0;
    int              height = 0;
    std::vector<int> data;
};

// measureText's answer.
struct CanvasTextMetrics
{
    float width = 0.0f;
};

// Context2D's state, as save() keeps it.
struct CanvasState
{
    CanvasStyle strokeStyle;
    CanvasStyle fillStyle;
    float       lineWidth                = 1.0f;
    std::string lineCap                  = "butt";
    // "" until written: an over-long miter is then cut off at a pen's limit,
    // where a written "miter" is bevelled past SVG's ratio, so the two differ.
    std::string lineJoin                 = "";
    float       miterLimit               = 10.0f;
    float       lineDashOffset           = 0.0f;
    float       globalAlpha              = 1.0f;
    std::string globalCompositeOperation = "source-over";
    std::string font                     = "10px sans-serif";
    std::string textAlign                = "start";
    std::string textBaseline             = "alphabetic";
    Color       shadowColor              = Color::rgba(0, 0, 0, 0);
    float       shadowBlur               = 0.0f;
    float       shadowOffsetX            = 0.0f;
    float       shadowOffsetY            = 0.0f;
    // Dil.WindingFill (1, the default) or Dil.OddEvenFill (0). fill(),
    // clip() and isPointInPath() also take the HTML canvas's "nonzero" or
    // "evenodd" for themselves.
    int         fillRule                 = 1;

    // Not fields: the transform, the dash pattern and the clip.
    Mat2D              xf;
    std::vector<float> dash;
    int                clip = -1;
};

// What getContext("2d") returns. See the top of the file.
class CanvasContext : public CanvasState
{
public:
    // B1: the path.
    void beginPath();
    void closePath();
    void moveTo(float x, float y);
    void lineTo(float x, float y);
    void quadraticCurveTo(float cx, float cy, float x, float y);
    void bezierCurveTo(float x1, float y1, float x2, float y2, float x, float y);
    void arc(float x, float y, float r, float a0, float a1, bool anticlockwise = false);
    void arcTo(float x1, float y1, float x2, float y2, float r);
    void rect(float x, float y, float w, float h);
    void roundedRect(float x, float y, float w, float h, float xr, float yr);
    void ellipse(float x, float y, float w, float h);
    void text(const std::string& s, float x, float y);
    void fill();
    void fill(const std::string& rule);
    void stroke();
    void clip();                                         // B5
    void clip(const std::string& rule);
    bool isPointInPath(float x, float y);
    bool isPointInPath(float x, float y, const std::string& rule);

    // B2
    void fillRect(float x, float y, float w, float h);
    void strokeRect(float x, float y, float w, float h);
    void clearRect(float x, float y, float w, float h);

    // B3
    void reset();
    void save();
    void restore();
    void translate(float x, float y);
    void scale(float x, float y);
    void rotate(float radians);
    void setTransform(float a, float b, float c, float d, float e, float f);
    void transform(float a, float b, float c, float d, float e, float f);
    void resetTransform();

    // B4
    void               setLineDash(const std::vector<float>& d);
    std::vector<double> getLineDash();   // a DIL list of reals
    CanvasGradient     createLinearGradient(float x0, float y0, float x1, float y1);
    CanvasGradient     createRadialGradient(float x0, float y0, float r0, float x1, float y1, float r1);
    CanvasGradient     createConicalGradient(float x, float y, float angle);
    CanvasPattern      createPattern(const std::string& source, const std::string& repetition);
    CanvasPattern      createPattern(Item* image, const std::string& repetition);

    // B6
    void drawImage(const std::string& src, float dx, float dy);
    void drawImage(const std::string& src, float dx, float dy, float dw, float dh);
    void drawImage(const std::string& src, float sx, float sy, float sw, float sh, float dx, float dy, float dw,
                   float dh);
    void drawImage(Item* src, float dx, float dy);
    void drawImage(Item* src, float dx, float dy, float dw, float dh);
    void drawImage(Item* src, float sx, float sy, float sw, float sh, float dx, float dy, float dw, float dh);
    void drawImage(const CanvasImageData& src, float dx, float dy);

    // B7
    void              fillText(const std::string& s, float x, float y, float max_width = -1.0f);
    void              strokeText(const std::string& s, float x, float y, float max_width = -1.0f);
    CanvasTextMetrics measureText(const std::string& s);

    // B8
    CanvasImageData getImageData(float x, float y, float w, float h);
    void            putImageData(const CanvasImageData& d, float dx, float dy);
    CanvasImageData createImageData(float w, float h);
    CanvasImageData createImageData(const CanvasImageData& like);

    Canvas* canvas_ = nullptr;

private:
    friend class Canvas;
    friend CanvasContext canvas_get_context(const std::string& kind);
    // The fields to the Canvas, and back.
    void push();
    void pull();
};

// getContext("2d") inside onPaint: the Canvas painting. `kind` is accepted and
// ignored -- there is only "2d".
CanvasContext canvas_get_context(const std::string& kind);

// Canvas itself. dilc wires on_paint to its onPaint handler, and the other two
// signals to theirs, in the constructor.
class Canvas : public ItemContainer
{
public:
    Canvas();
    ~Canvas() override;

    void (*on_paint)(void*) = nullptr;
    void*  paint_ctx        = nullptr;
    void (*on_painted)(void*) = nullptr;
    void*  painted_ctx        = nullptr;
    void (*on_image_loaded)(void*) = nullptr;
    void*  image_loaded_ctx        = nullptr;

    // renderTarget: Canvas.FramebufferObject: dilc points this at
    // fill_path_stencil(), and a colour fill of more than kStencilPoints
    // points is drawn by stencil and cover rather than cut into triangles.
    void (*stencil_fill)(DrawList& dl, const Path& p, uint32_t col, FillRule rule) = nullptr;
    static constexpr int kStencilPoints = 64;

    // The context as a method: canvas.getContext("2d").
    CanvasContext getContext(const std::string& kind);

    // onPaint again at the next frame.
    void requestPaint();
    void markDirty(const Rect& r) { (void)r; requestPaint(); }

    // Pictures by URL (what drawImage and createPattern name): loaded once,
    // onImageLoaded when one is ready. drawImage loads what it names too.
    void loadImage(const std::string& url);
    void unloadImage(const std::string& url);
    bool isImageLoaded(const std::string& url);
    bool isImageLoading(const std::string& url);
    bool isImageError(const std::string& url);

    // A function of the screen, run at the next frame with the time in ms;
    // the id cancels it.
    // `fn` hears the time in ms since the program's first frame (a browser's
    // counts from the page's start; frame_origin()): as a double, and not the
    // host's clock, which counts from the machine's start -- a float of that
    // steps by 64 ms on a phone ten days up, and an int of it overflows on
    // the 25th day.
    int  requestAnimationFrame(void (*fn)(void*, const Ctx&, double), void* ctx);
    void cancelRequestAnimationFrame(int id);

    // What it shows, as a PNG: a data URL, or a file. Context2D's pixels,
    // one a dp.
    std::string toDataURL(const std::string& mime = "image/png");
    bool        save(const std::string& path);

    bool available() const { return true; }

    void paint(const Ctx& c) override;
    void tick(const Ctx& c) override;

    // Its size in its own dp, as the last frame laid it out.
    float width_dp() const { return last_w_ > 0.0f ? last_w_ : 0.0f; }
    float height_dp() const { return last_h_ > 0.0f ? last_h_ : 0.0f; }

    // The implementation's: one operation of the list. Public for the
    // context, which records them.
    struct Op;
    struct Clip;
    struct Picture;
    CanvasState state_;

    void record(Op&& op);
    int  add_clip(const PainterPath& path, FillRule rule);
    void clear_all();
    // A clear of the whole canvas under clip `k`: what was drawn only inside
    // k's region -- under k, or under a clip within it -- is gone.
    void clear_within(int k);
    // How many ops and clips the canvas keeps (for tests).
    size_t op_count() const { return ops_.size(); }
    size_t clip_count() const { return clips_.size(); }
    void clear_rect(float x, float y, float w, float h);
    Image* image_for(const std::string& url);
    CanvasImageData pixels(int x, int y, int w, int h);
    PainterPath& path() { return path_; }
    std::vector<CanvasState>& stack() { return stack_; }

    // The current path while it is one rectangle and nothing else -- rect()
    // or roundedRect() with round corners, under no turn or stretch -- in
    // canvas dp: a fill of it casts its shadow per pixel, with no layer.
    // Holds while the path still has `steps` steps.
    struct BoxHint
    {
        size_t steps = 0;
        Vec2   a, b;
        float  r = 0.0f;
    };
    BoxHint box_hint_;

private:
    friend class CanvasContext;

    void draw_ops(DrawList& dl, const Ctx& c, Vec2 origin, float s, bool frame);

    std::vector<std::unique_ptr<Op>>   ops_;
    std::vector<std::unique_ptr<Clip>> clips_;
    std::vector<CanvasState>           stack_;
    PainterPath                        path_;      // the current path, in canvas dp

    std::vector<std::unique_ptr<Picture>> pictures_;

    struct Frame
    {
        int   id;
        void (*fn)(void*, const Ctx&, double);
        void* ctx;
    };
    std::vector<Frame> frames_;
    int                next_frame_id_ = 1;

    bool  dirty_  = true;
    float last_w_ = -1.0f, last_h_ = -1.0f, last_s_ = 0.0f;
    Ctx   last_ctx_{};             // the last frame's, for pictures read between frames
    bool  have_ctx_ = false;
};

} // namespace dil
