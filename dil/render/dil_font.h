// DIL - fonts: faces, glyphs, the atlas they are packed into, and the text
// measuring, wrapping, eliding and drawing everything above is written on.
//
// A face is a TTF read from /system/fonts, an APK asset or a file. Glyphs are
// rasterised with stb_truetype the first time a size asks for one and packed
// into an atlas page with stb_rect_pack, so nothing has to know in advance
// which sizes or faces a screen will use -- which is what makes font families,
// weights and italics, and a pixelSize that animates, work at all.
//
// Everything here is in px. A line advances by the pixel size unless a style
// says otherwise, which is what every DIL layout is measured with.
//
// The layer below the runtime: this file knows about DrawList and nothing else
// of DIL's.
#pragma once

#include <math.h>
#include <stdint.h>
#include <stddef.h>

#include <string>
#include <utility>
#include <vector>

#include "dil/render/dil_draw.h"

namespace dil {
namespace font {

// One TTF at one weight and slant. Owned by the font system, alive for the
// process: a UI has a handful of faces and keeps drawing with them.
struct Face;

//-----------------------------------------------------------------------------
// Loading
//-----------------------------------------------------------------------------

// Null if the file cannot be read or is not a font DIL understands.
Face* load_file(const char* path);

// `copy` false borrows the bytes, which must outlive the process -- what a face
// embedded in the binary by dilc is.
Face* load_memory(const void* data, size_t size, bool copy);

// A face loaded (and copied) from bytes, remembered under `name` the way
// load_file() remembers a path: the same name gives back the same face rather
// than another copy of the font -- faces are never freed, so a FontLoader in a
// delegate would otherwise leak one per copy, and each would also get glyph
// sets of its own in the atlas. find_named() looks without loading.
Face* find_named(const char* name);
Face* load_named(const char* name, const void* data, size_t size, bool copy = true);

// The first face that loads out of a list of candidates, which is how a host
// asks for "whatever this platform calls the UI font".
Face* load_first(const char* const* paths, int count);

//-----------------------------------------------------------------------------
// Families
//-----------------------------------------------------------------------------
//
// A screen asks for a family, a weight and a slant; the registry answers with
// the nearest face it has. A host registers what it has up front, and may leave
// a resolver for the rest -- looking a family up in /system/fonts is the
// platform's business, not DIL's.

// Weights, and any number in between: 400 is normal and 700 is bold.
enum Weight
{
    WeightThin       = 100,
    WeightLight      = 300,
    WeightNormal     = 400,
    WeightMedium     = 500,
    WeightDemiBold   = 600,
    WeightBold       = 700,
    WeightExtraBold  = 800,
    WeightBlack      = 900,
};

void register_face(const char* family, int weight, bool italic, Face* f);

// Bumped by anything that can change what select() answers: a default, a
// registration, a resolver, and what a resolver was asked. A caller that keeps
// an answer compares this.
uint32_t generation();

// What a family, a weight and a slant came to. When the nearest face is not
// the one asked for -- a family with only one file, which is how a phone ships
// Roboto now -- the difference is made up by thickening or slanting the glyph,
// the way every text engine does when a face is missing.
struct Selected
{
    Face* face        = nullptr;
    int   fake_bold   = 0;      // 0 none, 1 medium (500), 2 bold (600 and up)
    bool  fake_italic = false;
};
Selected select(const char* family, int weight, bool italic);

// Whether the face has a glyph of its own for a code point.
bool has_glyph(Face*, char32_t cp);

// The face for exactly this, or the nearest: the same family at the closest
// weight, then that family upright, then the default family, then the default
// face. Null only when nothing has been loaded at all.
Face* face_for(const char* family, int weight, bool italic);

// Called once per (family, weight, italic) the registry has never been given,
// so a host can go and find it. The answer, null included, is remembered.
using Resolver = Face* (*)(const char* family, int weight, bool italic);
void set_resolver(Resolver r);

// The last resort for a code point that no loaded face has: a face the host may
// load on demand (Windows: a CJK face for kana and ideographs, a symbol face for
// arrows), asked once per code point and remembered. Null when it has none. A
// phone needs no such thing -- /system/fonts is loaded by name as it is asked --
// so only a desktop host sets one.
using FallbackLoader = Face* (*)(char32_t cp);
void set_fallback_loader(FallbackLoader fn);

// What text is drawn with when nothing names a face, and the size it is drawn
// at when nothing gives one. A host sets both once, after the graphics are up.
void  set_default(Face* f, float px);
void  set_default_family(const char* family);
Face* default_face();
float default_size();
// The display scale set_default()'s size was worked out for (a host's
// `16 * scale`): from then on the default size follows the scale of the frame
// being built, as every length in dp does. Without it the size stayed what it
// was at start, so a window dragged to a monitor of another DPI -- or two
// windows on two such monitors -- drew every Text that names no size at the
// first monitor's (review 2026-11-14). A set_default() that changes the face
// or the size takes it back: that size is in pixels again until this is said.
void  set_default_scale(float scale);
// The family text falls back to: the style's (below) when it set one, else the
// host's.
const char* default_family();

// A style's own face, preferred to the host's default family for everything
// that names none -- the Material You style's Roboto Flex, when the app packed
// it (dil/fonts/roboto-flex). Set from the style's static initialiser, so it
// comes before the host's set_default_family() and survives it. A family the
// registry cannot find falls back to the host's default, as any family does.
void        set_style_family(const char* family);
const char* style_family();   // "" when none was set

// `pixel_size`, or the default size when it is 0.
float size_px(float pixel_size);

// The application font: setFont. What a plain Text, a
// TextInput and the metrics elements written in the app's own .dil files draw
// in when they name no family and no size of their own; the controls go on
// drawing in the style's face and at the style's sizes.
//
//     dil::font::set_app_font("Open Sans", 17);   // main.cpp, before run()
//
// `size_dp` is in dp, like every length a screen writes; 0 leaves the size to
// the host's default, and an empty family leaves the face to it. Call it any
// time -- a screen picks the change up on its next layout. The face has to be
// one the registry can find: a FONTS entry (dil_android_app), a FontLoader, or
// a family the platform has.
void        set_app_font(const char* family, float size_dp);
const char* app_family();     // "" when none was set
float       app_size();       // dp; 0 when none was set

// What an element asks for, with the app font filled in: `family` when it
// names one, else the app's family when `app` (it was written in the app's
// own files -- dilc says so) and one is set, else null, the default family.
const char* text_family(const std::string& family, bool app);
// `pixel_size`, else the app's size in px when `app` and one is set, else the
// default size.
float       text_px(float pixel_size, bool app);

// The dp-to-px scale of the frame being built, which the app font's size is
// multiplied by. Set by dil::begin_*() each frame.
void  set_frame_scale(float scale);
float frame_scale();

// What a face says of itself: its family -- the typographic family (name id
// 16) when the file has one, which is the name shared by all the family's
// weights, else the family (id 1) -- and its weight and slant, from the OS/2
// table (usWeightClass, fsSelection), or from head.macStyle when it has none.
std::string typographic_family(Face*);
void        face_style(Face*, int* weight, bool* italic);

//-----------------------------------------------------------------------------
// Metrics
//-----------------------------------------------------------------------------
//
// Computed from the face's own scaled metrics, so they are exact at any size
// rather than a baked size scaled -- but they are the numbers DIL's screens
// were measured against,
// because a TrueType advance is linear in the pixel size.

// The family the file calls itself, from its name table; empty when it says
// nothing. What a FontLoader registers under unless a screen names one.
std::string family_name(Face*);

float ascent(Face*, float px);
float descent(Face*, float px);       // negative, as the font file has it
float line_gap(Face*, float px);
float line_height(Face*, float px);   // = px; see the note at the top

// Where an underline goes and how thick it and a strikeout are, in pixels: the
// face's own post table (underlinePosition, underlineThickness); `under` is the
// line's top, below the baseline. A face with none gets a line a little under
// the baseline, thicker with the size and the weight.
void decoration_metrics(Face*, float px, int weight, float& under, float& thick);

// A run's underline and strikeout (Span::deco) from x0 to x1, for face `f` at
// `px` (`bold` thickened) on the baseline `base`: placed as text
// node puts them, by decoration_metrics(), a strikeout a third of the ascent up.
void draw_decoration(DrawList* dl, Face* f, float px, int bold, uint8_t deco, float x0, float x1, float base,
                     uint32_t col);

// How far down its text line `i` starts, for lines `lh` apart: rounded to a
// whole pixel, since the glyph bitmaps have no vertical oversampling and a
// line between two rows would be smeared across both. draw(), hit() and
// what is drawn along the lines (a Text's underline) all place lines so.
float line_offset(size_t i, float lh);

// Where text put at `v` lands: the whole unit at or below it, but a place a
// hair under a whole unit (float error from a move added up step by step:
// a SwipeDelegate slid open and back left its label at 21.999998) is that
// unit -- floorf() alone drew the label a whole pixel left (review
// 2026-11-24b). draw(), hit(), line_left() and the phase a Text's recording
// is kept at all snap so.
inline float snap_down(float v) { return floorf(v + 1.0f / 64.0f); }

// Whether a size is the em, CSS and Slint, rather than DIL's own,
// the height of the line. Off by default, which is what every DIL screen was
// measured with; the material2 style turns it on (its theme.dil), so an app
// ported draws its `font.pixelSize: 14`. With it on the line
// is the face's own ascent + descent + gap, not the size. Call before any text
// is measured.
void set_em_sizes(bool on);
bool em_sizes();

// A style's own text size, written as the height of the line, as the size to
// draw it at: `px` itself, or with em sizes on (an app built with FONT_SIZES
// argb on a style other than material2) the em that gives the style's face the
// same glyphs. What those styles' theme.dil type sizes go through, so that the
// app's sizes can be as before while the controls stay as the style drew them.
float style_px(float px);
// ...and for a style whose type sizes are the em, as Material 3's type scale's
// are (material, materialyou): `em` itself with em sizes on, else the line
// height that draws the style's face at that em.
float style_em_px(float em);
float advance(Face*, char32_t cp, float px);

// What a face's pair kerning moves `b` by when it follows `a` at this size, in
// px: usually negative ("To", "AV", "P."), 0 for most pairs. Its GPOS pair
// adjustments, or its older kern table when GPOS has none (Open Sans). 0 when
// either character is drawn from another face (a fallback), or with kerning off.
// Text laid out here adds it between neighbours of one face and size; an editor
// summing advances itself adds it after `a`, so the caret before `b` is where
// `b` is drawn.
float kern(Face*, char32_t a, char32_t b, float px);

// Pair kerning on (the default) or off: every width and position
// as they were before DIL kerned. Call before any text is measured.
void set_kerning(bool on);
bool kerning();

// How glyphs are turned into pixels. Stb (the default, every platform):
// stb_truetype's outlines, unhinted, 2x horizontal oversampling -- smooth, and
// soft at small sizes next to the system's own text. On Windows two more
// (dil_font_dwrite.cpp, which only an app that calls set_raster() links):
//   DWrite          DirectWrite's hinted glyphs (GDI-classic grid fitting),
//                   greyscale, each put on whole device pixels: stems one
//                   pixel wide, as Win32 text has them.
//   DWriteClearType the same with ClearType's three subpixels, drawn with
//                   dual-source blending (Direct3D 11 only; under another
//                   backend, a scale or a rotation it falls back to DWrite).
//                   Right over an opaque background; over a see-through one
//                   the colour fringes show.
// Widths and positions are the same in all three (the advances are the
// outline's own); only the ink differs. Changing it wipes the atlas. Whether
// it took: raster() says what is in force (Stb where DirectWrite is missing).
enum class Raster : uint8_t { Stb, DWrite, DWriteClearType };
void   set_raster(Raster mode);
Raster raster();

// Which faces DWrite / DWriteClearType draw smoothed up and down as well as
// across (DirectWrite's NATURAL_SYMMETRIC, no grid fitting) instead of
// GDI-classic's, whose rows are not smoothed: an unhinted face's horizontal
// strokes come out one row here and two there (Segoe Fluent Icons).
//   Classic   none: GDI-classic for every face (the default).
//   Unhinted  TrueType faces with no hinting (no fpgm, prep or cvt): icon
//             fonts mostly; hinted text faces stay as they were.
//   Gasp      those, and every face at the sizes its 'gasp' table asks for
//             symmetric smoothing at -- what Windows' own text follows (Segoe
//             UI above 19 px: larger text softer than now).
// dil_app(... GLYPH_SMOOTHING UNHINTED|GASP) calls it before the first frame
// (dil_app_win32.cpp). Widths and positions do not change; changing it wipes
// the atlas. Stb ignores it. Windows only, as set_raster() is (both live in
// dil_font_dwrite.cpp).
enum class Smoothing : uint8_t { Classic, Unhinted, Gasp };
void      set_smoothing(Smoothing mode);
Smoothing smoothing();

// The extra width a thickened glyph takes, which is what makes a synthetic
// bold measure wider than the face it was made from.
float embolden_by(float px, int level = 2);   // level 1 is a medium, 2 a bold

// Convenience for the common "the default face" case.
inline float ascent(float px)                { return ascent(default_face(), px); }
inline float line_height(float px)           { return line_height(default_face(), px); }
inline float advance(char32_t cp, float px)  { return advance(default_face(), cp, px); }
inline float kern(char32_t a, char32_t b, float px) { return kern(default_face(), a, b, px); }

//-----------------------------------------------------------------------------
// Laying text out
//-----------------------------------------------------------------------------

// How a line that does not fit is broken.
enum class Wrap : uint8_t
{
    None,        // one line, however long
    Word,        // between words, and mid-word only when one word cannot fit
    Anywhere,    // between any two characters
    WordOrAny,   // Text.Wrap: words first, anywhere when a word is too long
};

// Where the ellipsis goes when the text does not fit. MiddleStart and
// MiddleEnd are DIL's own : the ellipsis a quarter and three
// quarters of the way along, so more of the end or of the start is kept.
enum class Elide : uint8_t { None, Left, Right, Middle, MiddleStart, MiddleEnd };

// The share of the room left of the ellipsis that goes to the text before it,
// for the middle elides.
inline float elide_head_share(Elide e)
{
    return e == Elide::MiddleStart ? 0.25f : e == Elide::MiddleEnd ? 0.75f : 0.5f;
}

// A run of the text with one look. Plain text is one span over all of it; rich
// text is one per piece. `face` null and `px` 0 mean "the style's".
struct Span
{
    size_t   from = 0, to = 0;
    Face*    face = nullptr;
    float    px   = 0.0f;
    uint32_t col  = 0;
    bool     has_col    = false;
    bool     has_style  = false;   // fake_bold / fake_italic below apply
    int      fake_bold   = 0;
    bool     fake_italic = false;
    // A line under it (kUnderline) or through it (kStrikeOut): rich text's
    // <u>, <s> and links, drawn by draw() along the glyphs the span covers.
    uint8_t  deco        = 0;
};
constexpr uint8_t kUnderline = 1, kStrikeOut = 2;

struct Style
{
    Face* face = nullptr;
    float px   = 0.0f;

    // Set when the face is not the weight or the slant that was asked for; see
    // Selected. Thickening widens a glyph, so it changes the metrics too.
    int  fake_bold   = 0;
    bool fake_italic = false;

    // What one line advances by. 0 is the pixel size, which is what DIL has
    // always measured a line of text as.
    float line_height = 0.0f;

    // Complex text (TEXT bidi / shaping, dil/cmake/dil_text.cmake); ignored
    // when the app did not ask for it.
    //   dir          0 the first strong character decides, 1 left to right, 2 right to left
    //   rtl_default  the direction of a paragraph with no strong character (the
    //                language is right to left, or the item is mirrored)
    //   lang         BCP 47 tag the shaper is told ("ar", "sr-Latn"), null: the active language
    uint8_t     dir         = 0;
    bool        rtl_default = false;
    const char* lang        = nullptr;

    // Hyphenation (HYPHENATION, dil/cmake/dil_text.cmake): break words with a
    // hyphen where the language's patterns allow (`hyph_lang`, null: `lang`);
    // soft hyphens are honoured whatever this says.
    bool        hyphenate   = false;
    const char* hyph_lang   = nullptr;

    // Distance-field glyphs (`renderType: Text.DilRendering`): one picture of
    // each glyph, of how far each texel is from its outline, drawn at any size
    // and sharp under any scale. Only once use_sdf_text() has linked them
    // (dil_text_sdf.cpp); before that, and for colour glyphs and complex
    // lines, the ordinary glyphs.
    bool        sdf         = false;

    // A line drawn from exactly the x it is given, rather than from the whole
    // pixel at or before it: a run that carries on one drawn before it (an
    // editor's selection, a rich span), whose x is the first run's whole
    // pixel plus where the line has got to, so its glyphs land where one run
    // would have put them.
    bool        exact_x     = false;

    // A tab moves to the next stop, 80 dp apart from where its line starts,
    // as in a Text. Off, it is a blank as wide as a space: an editor,
    // whose caret positions are the characters' own advances.
    bool        tab_stops   = true;

    // font.letterSpacing and font.wordSpacing, in pixels: added after
    // every character, and after every space as well (U+0020, U+00A0).
    float       letter_spacing = 0.0f;
    float       word_spacing   = 0.0f;

    // font.capitalization: Font.SmallCaps. A lowercase letter is drawn as its
    // capital at 70% of the size, on the baseline, synthesised -- or,
    // on a shaped line of a face that has them (OpenType smcp, with HarfBuzz),
    // as the face's own small capitals.
    bool        small_caps     = false;

    // What each space (U+0020) is widened by, in pixels, besides any
    // justification draw() works out: an editor drawing a justified line a
    // run at a time, whose caret positions already hold it.
    float       space_extra    = 0.0f;
};

// One laid-out line. `from`..`to` is what is drawn; a middle elide draws
// `from2`..`to2` after the ellipsis as well.
struct Line
{
    size_t from = 0, to = 0;
    size_t from2 = 0, to2 = 0;
    float  width = 0.0f;

    // 0 none, 1 before the first run, 2 between the runs, 3 after.
    uint8_t ellipsis = 0;

    // A line of complex text (bidi, shaped): its glyphs and clusters are
    // Layout::glyphs [g_from, g_to) and Layout::clusters [c_from, c_to), already
    // in the order they are drawn, and `from`/`to` are only the logical range.
    // Empty for every line of plain left-to-right text, which is drawn as it
    // always was.
    uint32_t g_from = 0, g_to = 0;
    uint32_t c_from = 0, c_to = 0;
    bool     rtl    = false;     // the paragraph's direction
    bool     cx     = false;     // laid out by the complex path

    // The line ends in a hyphen the text does not have: a word was broken across
    // two lines. Drawn after the last character and counted in `width`.
    bool     hyphen = false;

    // Its box, as lay_out() works it out: `top` from the layout's top and
    // `base`, its baseline, from its own top, both whole pixels, and `h` its
    // height. Every run on it sits on that one baseline: a span
    // bigger than the text (<font size>) makes the line taller and moves the
    // rest down to its baseline, rather than hanging from the line's top and
    // spilling into the next. A line with no bigger span is `lh` tall, its
    // top the rounded i x lh it always was. `h` 0: a line with no box.
    float    top  = 0.0f;
    float    base = 0.0f;
    float    h    = 0.0f;
};

// One glyph of a complex line, where it is drawn: `x` from the left edge of the
// line's own width (alignment is added at draw time), `y` below the baseline's
// usual place. `byte` is the start of its cluster in the text, for the spans'
// colours.
struct PlacedGlyph
{
    Face*    face = nullptr;
    uint32_t gid  = 0;
    float    x = 0.0f, y = 0.0f;
    float    px = 0.0f;
    // Where `y` puts its baseline below a line's top -- its span's own face's
    // rounded ascent -- and how far that face's line box reaches below it:
    // what its line's box (Line::base, Line::h) is made from.
    float    asc = 0.0f, below = 0.0f;
    uint32_t byte = 0;
    uint8_t  bold = 0;
    bool     slant = false;
    bool     blank = false;      // a space: advanced over, never drawn
};

// One cluster -- the glyphs of one or more characters that cannot be told apart,
// a letter with its marks, a ligature -- as it sits on a complex line, in drawing
// order: what hit-testing and the caret are made of.
struct Cluster
{
    uint32_t byte_from = 0, byte_to = 0;   // in the text, logical
    float    x0 = 0.0f, x1 = 0.0f;        // on the line, left to right
    bool     rtl = false;
    uint8_t  level = 0;                    // its embedding level, after L1
};

struct Layout
{
    std::vector<Line> lines;
    float w = 0.0f;
    float h = 0.0f;

    // What the complex lines are made of; empty unless one was laid out.
    std::vector<PlacedGlyph> glyphs;
    std::vector<Cluster>     clusters;

    // Something was left out: Text.truncated.
    bool truncated = false;
};

// `wrap_w` 0 means no limit. `max_lines` 0 means no limit.
void lay_out(Layout& out, const Style& st, const char* begin, const char* end,
             const Span* spans, int span_count,
             float wrap_w, Wrap wrap, int max_lines, Elide elide);

// The whole of `begin`..`end` as one span, which is what a plain Text is.
void lay_out(Layout& out, const Style& st, const char* begin, const char* end,
             float wrap_w, Wrap wrap, int max_lines, Elide elide);

// `at` is the top-left of the first line's box. `align` is 0 left, 1 centre,
// 2 right, 3 justified (Text.AlignJustify: a line's spaces widened until it
// fills the box, but for a paragraph's last line, which goes by its own
// direction), 4 by each line's own direction (implicit alignment: left
// for a left-to-right paragraph, right for a right-to-left one), and `box_w`
// the width to align inside (0 means the layout's own).
constexpr int kAlignJustify = 3;
constexpr int kAlignAuto    = 4;
void draw(DrawList* dl, const Style& st, const Layout& lay, const char* base,
          const Span* spans, int span_count, Vec2 at, uint32_t col,
          int align = 0, float box_w = 0.0f);

// Where draw(), given the same arguments, puts the character under `p`: its
// byte offset in `base`, or kNoHit between lines, past a line's end or on an
// ellipsis. What Text.linkAt() asks.
constexpr size_t kNoHit = (size_t)-1;
size_t hit(const Style& st, const Layout& lay, const char* base, const Span* spans, int span_count,
           Vec2 at, int align, float box_w, Vec2 p);

// Where line `i` of `lay` starts across, for a box `box_w` wide (0: the
// layout's own) whose left edge is `x`: aligned as draw() aligns it -- `align`
// as draw() takes it, kAlignAuto by the line's own direction -- and rounded
// down. draw(), hit() and what is drawn along the lines all place lines so.
float line_left(const Style& st, const Layout& lay, const char* base, size_t i, float x, int align,
                float box_w);

// What each space inside line `i` is widened by when `align` is
// kAlignJustify: 0 for any other alignment, a paragraph's last line, an elided
// or a shaped one, or a line with no space inside it.
float justify_space(const Layout& lay, const char* base, size_t i, int align, float box_w);

//-----------------------------------------------------------------------------
// A line of an editor
//-----------------------------------------------------------------------------
//
// What TextInput and TextEdit hold their text as -- code points -- laid out as one
// line, for the three things an editor asks of it: where the caret is at a
// position, which position is at an x, and where a selection is drawn. A line of
// plain left-to-right text is not laid out here (`cx` false): the editor goes on
// summing advances for it, as it always did. A line with a right-to-left
// character, a shaped script or an emoji (TEXT bidi, shaping, emoji) is, and then
// positions and x are not in the same order, so only these functions know.
struct EditLine
{
    bool                  cx  = false;
    bool                  rtl = false;      // the line's paragraph direction
    Layout                lay;              // one line
    std::string           u8;               // the text of [from, to)
    std::vector<uint32_t> cp_byte;          // byte of each code point of the range, then the end
    size_t                from = 0;         // where the range starts in the editor's text
};

// Whether code points [from, to) of `s` need the complex path.
bool edit_complex(const Style& st, const std::u32string& s, size_t from, size_t to);

// Lays them out into `e`, as one line however long, trailing blanks included.
void edit_layout(EditLine& e, const Style& st, const std::u32string& s, size_t from, size_t to);

float  edit_width(const EditLine& e);
// The x of the caret at position `pos` (from <= pos <= to), from the line's left edge.
float  edit_caret_x(const EditLine& e, size_t pos);
// The position nearest `x`.
size_t edit_position_at(const EditLine& e, float x);
// The stretches of the line [a, b) is drawn over, left to right: one or more.
void   edit_selection(const EditLine& e, size_t a, size_t b, std::vector<std::pair<float, float>>& out);
// Draws the line at `at`, [sel_a, sel_b) in `sel_col`.
void   edit_draw(DrawList* dl, const Style& st, const EditLine& e, Vec2 at, uint32_t col, size_t sel_a,
                 size_t sel_b, uint32_t sel_col);

//-----------------------------------------------------------------------------
// The simple forms, which most text uses
//-----------------------------------------------------------------------------

struct Measured
{
    float w = 0.0f;
    float h = 0.0f;
    int   lines = 0;
};
Measured measure(Face*, float px, const char* begin, const char* end, float wrap_w = 0.0f);

// Where a line has to break so that it fits in `wrap_w`, as a pointer into
// [begin, end). Word wrapping, breaking mid-word only when one word cannot fit.
const char* wrap_position(Face*, float px, const char* begin, const char* end, float wrap_w);

void draw(DrawList* dl, Face*, float px, Vec2 at, uint32_t col,
          const char* begin, const char* end, float wrap_w = 0.0f);

// Code points [from, to) of `s`, the pen starting at `at`. What the text
// editors use, which have their text as code points already and do their own
// wrapping.
void draw(DrawList* dl, Face*, float px, Vec2 at, uint32_t col,
          const std::u32string& s, size_t from, size_t to);

// The same with a style: its size, and the bold and slant it synthesises when
// the family has no face for them -- what an editor showing rich text draws a
// run with -- and the advance of one code point in it, emboldening included.
void  draw(DrawList* dl, const Style& st, Vec2 at, uint32_t col,
           const std::u32string& s, size_t from, size_t to);
// Spacing and small capitals included, as a line walk measures them, so an
// editor's caret lands where draw() puts the glyph.
float advance(const Style& st, char32_t cp);
float kern(const Style& st, char32_t a, char32_t b);

// The same on the default face, which is what the editors want and saves them
// naming it at every call.
inline void draw_at(DrawList* dl, float px, float x, float y, uint32_t col,
                    const std::u32string& s, size_t from, size_t to)
{
    draw(dl, default_face(), px, Vec2(x, y), col, s, from, to);
}

//-----------------------------------------------------------------------------
// The atlas
//-----------------------------------------------------------------------------

// Called once at the top of a frame: makes sure a page exists, publishes its
// white pixel to draw_shared(), and hands the GPU whatever was rasterised
// since the last call.
void frame_begin();

// The graphics context went away (an Android surface teardown): every page has
// to be uploaded again. The pixels are kept, so nothing is re-rasterised.
void graphics_lost();

// Moves whenever a page is wiped to make room. Anything that kept vertices
// pointing into the atlas -- a paint cache, a Canvas op, a Text's quads -- keys
// on it: after a wipe those texture coordinates name other glyphs.
uint32_t atlas_epoch();

// Forgets every glyph and wipes every page, as if nothing had been drawn yet;
// the white block and the pinned blocks are packed again (their ids stay
// valid). For dil::test: each Screen starts from an empty atlas, so where a
// glyph lands -- and so a golden's edge pixels -- does not depend on which
// tests ran before it. Moves atlas_epoch().
void reset_atlas();

// Hands the GPU every glyph rasterised since the last call: one upload per
// page that changed, of the rows that changed, rather than one per glyph.
// dil::end() calls it before anything draws; so does anything that renders
// part-way through a frame (render_to_rgba).
void flush_uploads();

// A block of the first page that is never wiped, for a small table a shape
// samples (a RectangularGlow's profile): w x h one-channel pixels, copied.
// Drawing from the same page as the glyphs and the white block keeps them in
// one draw call. False when the page has no room left; the caller then makes
// a texture of its own.
struct AtlasBlock
{
    TextureId tex = 0;     // the page's texture, current for this frame
    float     u0 = 0.0f, v0 = 0.0f;   // the block's first texel's corner
    float     du = 0.0f, dv = 0.0f;   // one texel, in uv
};
bool pinned_block(int w, int h, const uint8_t* pixels, int& id);
// The block's coordinates this frame (the texture is re-made after a lost
// context, so they are asked for at every draw rather than kept).
bool pinned_block_at(int id, AtlasBlock& out);

// What the atlas is costing, for the size report and the inspector.
struct AtlasStats
{
    int pages  = 0;
    int glyphs = 0;
    int faces  = 0;
    int page_w = 0, page_h = 0;
};
AtlasStats atlas_stats();

#ifdef DIL_SOFT
// Glyphs made ahead of time, for a device short of memory. The first page of
// the atlas -- its pixels, and where each glyph on it is -- written out by a
// run of the app somewhere with memory to spare (the simulator's
// --bake-glyphs), carried in the device's program and drawn from where it
// lies: the page then costs no memory and its glyphs no time. A glyph the run
// never drew is made on the device as it always was, on a page of its own.
//
// write_baked(): the page as it is now, to a file. False when it could not be
// written, or there is no page. `whole_sets`: first, every character each face
// has, at every size and weight the run drew any of it in -- so a number the
// run never showed is there too. For faces cut to what the app writes
// (FONT_SUBSET); a whole face's set would not fit a page.
bool write_baked(const char* path, bool whole_sets = true);
// adopt_baked(): before the first frame and after every face is loaded, in
// the order they were when the page was written. `data` has to stay where it
// is. False, with the reason logged and nothing changed, when it is not this
// build's page: another page size, other faces, a page already there.
bool adopt_baked(const void* data, size_t size);
// How many of the atlas's pages are drawn from where they were adopted.
int baked_pages();
// In a build with no TrueType code (DIL_FONT_BAKED: no font files, and nothing
// that reads them -- text is laid out from the baked file's own tables, and a
// size that was not baked is drawn from the nearest that was), the faces are
// the baked file's: adopt_baked() makes them, and this hands them out, with
// the weight each was registered at. Null past the last, and in any other build.
Face* baked_face(int index, int* weight);
#endif

} // namespace font
} // namespace dil
