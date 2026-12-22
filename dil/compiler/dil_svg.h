// dilc - SVG, compiled at build time into what dil::VectorIcon holds.
//
// An icon a person draws in an editor is an SVG, and the phone should not have
// to know that: dilc reads the file, keeps the shapes it draws -- every command
// of every path made absolute and reduced to moves, lines and cubics, every
// transform applied, every colour and stroke setting resolved -- and writes them
// out as static data (dil/runtime/dil_vicon.h). What the runtime does with it is
// one Path per shape and the fill and stroke a Shape already has.
//
// The subset is what an icon set uses: svg, g, path, rect, circle, ellipse,
// line, polyline and polygon; fill, stroke, stroke-width, -linecap, -linejoin,
// -miterlimit, fill-rule and the three opacities, as attributes or in `style`;
// transform; a viewBox. Anything else that would change what is drawn --
// gradients, clip paths, masks, filters, <use>, text, dashes -- is an error that
// says so, rather than an icon that is quietly wrong.
#pragma once

#include <stdint.h>

#include <ostream>
#include <string>
#include <vector>

namespace dilc {

// One drawn shape. The operations are dil::VectorOp's values.
struct SvgPath
{
    std::vector<uint8_t> ops;
    std::vector<float>   pts;
    uint32_t             fill         = 0;   // 0xAABBGGRR; alpha 0 is not painted
    uint32_t             stroke       = 0;
    float                stroke_width = 0.0f;
    float                miter_limit  = 4.0f;
    uint8_t              cap          = 0;   // dil::Cap
    uint8_t              join         = 0;   // dil::Join
    uint8_t              even_odd     = 0;
};

struct SvgIcon
{
    float vb_x = 0, vb_y = 0, vb_w = 0, vb_h = 0;
    float width = 0, height = 0;   // in dp: what the file says, or the viewBox's size
    std::vector<SvgPath> paths;
};

// Returns false with `error` set to "line N: what is wrong".
bool compile_svg(const std::string& text, SvgIcon& out, std::string& error);

// One or more icons as C++: for each, its static arrays and a `dil::VectorIcon`
// named kVec_<ident>. `ident` has to be a valid identifier and unique among the
// icons written into one file.
void emit_svg_data(std::ostream& o, const std::string& ident, const std::string& name,
                   const SvgIcon& icon);

// A name as something an identifier can hold.
std::string svg_ident(const std::string& name);

// One icon a build has compiled.
struct SvgEntry
{
    std::string name;   // what a source asks for: "icons/add.svg"
    SvgIcon     icon;
};

// The whole of what a generated file holds when it carries icons: the data of
// each, a table of them and the static object that registers the table when the
// program starts. Written inside an anonymous namespace of its own; the caller
// has `#include "dil/runtime/dil_vicon.h"` above.
void emit_svg_registry(std::ostream& o, const std::vector<SvgEntry>& icons);

} // namespace dilc
