// DIL - CSS for dil::doc: the cascade and the values it computes
// (https://www.w3.org/TR/css-cascade-4/), for every element of a parsed
// document. It styles; it does not lay out.
//
// Read: <style> elements and style="" (never <link> or @import), @media against
// the page, HTML's presentational attributes, and a default style sheet.
// Only the properties the layout can use are kept; the rest are ignored, as are
// values that do not parse.
//
// Lengths are layout units: 1 px = 1 pt = 1 unit, so an inch is 72.
#pragma once

#include "dil/doc/dil_html.h"

namespace dil {
namespace doc {
namespace css {

// What a percentage is a percentage of is the layout's to say.
struct Length
{
    float value = 0.0f;
    bool  percent = false;
    bool  is_auto = false;
};

enum class Display : uint8_t
{
    Inline, Block, ListItem, None, Table, RowGroup, Row, Cell, Caption, Column, ColumnGroup,
};
enum class Align : uint8_t { Start, Left, Right, Center, Justify };
enum class VAlign : uint8_t { Baseline, Sub, Super, Top, Middle, Bottom };
enum class WhiteSpace : uint8_t { Normal, NoWrap, Pre, PreWrap, PreLine };
enum class Transform : uint8_t { None, Capitalize, Uppercase, Lowercase };
enum class ListType : uint8_t
{
    Disc, Circle, Square, Decimal, LowerAlpha, UpperAlpha, LowerRoman, UpperRoman, None,
};
enum class Break : uint8_t { Auto, Always, Avoid };
enum class BorderStyle : uint8_t { None, Solid, Dashed, Dotted, Double };
enum Line : uint8_t { kUnderline = 1, kLineThrough = 2, kOverline = 4 };
enum Side { kTop = 0, kRight = 1, kBottom = 2, kLeft = 3 };

struct Style
{
    // Inherited.
    std::string family;                 // the font-family list, comma separated; "" = the default
    float       font_size = 12.0f;
    uint16_t    weight = 400;
    bool        italic = false;
    bool        small_caps = false;
    bool        visible = true;
    uint32_t    color = 0xFF000000u;    // packed 0xAABBGGRR, as every colour here
    float       letter_spacing = 0.0f;
    float       word_spacing = 0.0f;
    float       border_spacing = 0.0f;
    Length      text_indent;
    Align       align = Align::Start;
    WhiteSpace  white_space = WhiteSpace::Normal;
    Transform   transform = Transform::None;
    ListType    list_type = ListType::Disc;
    uint8_t     orphans = 2;            // lines a page break leaves behind, at least
    uint8_t     widows = 2;             // and carries over, at least
    bool        border_collapse = false;

    // Not inherited.
    Display     display = Display::Inline;
    VAlign      valign = VAlign::Baseline;
    uint8_t     decoration = 0;         // the element's own text-decoration lines
    uint8_t     lines = 0;              // with its ancestors': what is drawn
    Break       break_before = Break::Auto;
    Break       break_after = Break::Auto;
    Break       break_inside = Break::Auto;
    bool        has_background = false;
    uint32_t    background = 0;
    Length      margin[4];              // by Side
    Length      padding[4];             // honoured by lists and table cells only
    Length      width{ 0.0f, false, true };
    Length      height{ 0.0f, false, true };
    Length      max_width{ 0.0f, false, true };     // auto: none
    float       border_width[4] = { 0, 0, 0, 0 };       // 0 where the style is none
    BorderStyle border_style[4] = {};
    uint32_t    border_color[4] = { 0, 0, 0, 0 };
};

struct Env
{
    float    font_px = 12.0f;           // the size of "medium"
    uint32_t text = 0xFF000000u;
    uint32_t link = 0xFFFF0000u;
    float    page_w = 390.0f;           // what @media's width and height are
    float    page_h = 700.0f;
};

// One style for every node of `dom`, by its index. Only elements' are filled in:
// text takes its parent's.
std::vector<Style> compute(const html::Dom& dom, const Env& env);

// A CSS or legacy HTML colour as written, for tests and attributes.
bool parse_color(const std::string& text, uint32_t& out);

} // namespace css
} // namespace doc
} // namespace dil
