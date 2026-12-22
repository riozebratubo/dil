// DIL - dil::doc's layout: the model (dil_flow.h) placed in lines, boxes, tables
// and pages. CSS 2.1's block and table layout with CSS Fragmentation's page
// breaks, in one column.
//
// Coordinates are layout units down one long column: page p covers
// [p * page_h, (p + 1) * page_h) and keeps `margin` clear at its top and bottom.
#pragma once

#include "dil/doc/dil_doc.h"
#include "dil/doc/dil_flow.h"
#include "dil/render/dil_font.h"

namespace dil {
namespace doc {
namespace layout {

// How the characters under one element are drawn.
struct Look
{
    font::Face* face = nullptr;
    float       px = 12.0f;
    int         bold = 0;
    bool        slant = false;
    bool        small_caps = false;
    bool        visible = true;
    uint32_t    color = 0xFF000000u;
    bool        has_background = false;
    uint32_t    background = 0;
    uint8_t     lines = 0;              // css::Line
    float       rise = 0.0f;            // of the baseline, up
    css::VAlign valign = css::VAlign::Baseline;
    css::WhiteSpace white_space = css::WhiteSpace::Normal;
    css::Transform  transform = css::Transform::None;
    float       letter_spacing = 0.0f, word_spacing = 0.0f;
    float       ascent = 0.0f, below = 0.0f;      // above and under the baseline
};

struct Glyph
{
    float    x = 0.0f, advance = 0.0f;  // x from the column's left edge
    char32_t cp = 0;                    // as shown; 0 draws nothing
    int      at = 0;                    // its character in Block::text
    int      look = 0;
    int      link = -1;                 // the <a href> node
    int      picture = -1;              // the <img> node
    float    height = 0.0f;             // a picture's
};

struct Line
{
    int   block = 0;
    float x = 0.0f, y = 0.0f, w = 0.0f, h = 0.0f;    // w leaves out trailing spaces
    float base = 0.0f;
    int   g0 = 0, g1 = 0;
    int   from = 0, to = 0;             // characters of Block::text
    int   start = 0, len = 0;           // the same in UTF-16 units
    int   page = 0;
    bool  repeat = false;               // a table's header, shown again on a later page
};

struct Box
{
    float            x0 = 0.0f, y0 = 0.0f, x1 = 0.0f, y1 = -1.0f;
    bool             has_background = false;
    uint32_t         background = 0;
    float            border[4] = { 0, 0, 0, 0 };     // by css::Side
    css::BorderStyle style[4] = {};
    uint32_t         color[4] = { 0, 0, 0, 0 };
};

struct Marker
{
    int           line = 0;             // the line it stands beside
    int           look = 0;
    css::ListType type = css::ListType::Disc;
    int           number = 0;
    float         right = 0.0f;         // where the item's text starts
};

struct BlockBox
{
    float top = 0.0f, bottom = 0.0f;
};

struct Result
{
    std::vector<Look>     looks;
    std::vector<Glyph>    glyphs;
    std::vector<Line>     lines;
    std::vector<Box>      boxes;        // outer before inner
    std::vector<Marker>   markers;
    std::vector<BlockBox> blocks;       // by Flow::blocks
    float    height = 0.0f;
    int      pages = 1;
    bool     has_background = false;    // the <body>'s, over every page
    uint32_t background = 0;
};

Result run(const html::Dom& dom, const std::vector<css::Style>& styles, const flow::Flow& flow,
           const Options& options, const Pictures& pictures);

} // namespace layout
} // namespace doc
} // namespace dil
