// DIL - vector icons: an SVG that dilc compiled at build time.
//
// dilc reads the SVG an app ships (dil/compiler/dil_svg.cpp) and writes what
// is in it as static data: every drawn shape as a path of moves, lines and
// cubics in the icon's own coordinates, with the colour, stroke width, cap and
// join it was drawn with. Nothing on the device parses XML or an SVG path.
//
// An Image whose source names one draws it through the same path machinery a
// Shape uses (dil/render/dil_path.cpp), at the size it is displayed at, so it
// is as sharp on a 3x screen as on a 1x one; `tint` colours it the way
// it does a picture. The painter is its own translation unit and is linked
// only by an app that has compiled an icon in: what the generated code
// registers reaches it, and Image reaches it through a pointer.
#pragma once

#include <stdint.h>

#include <memory>

namespace dil {

// The operations of a compiled path. A point is two floats in `pts`, in order.
enum VectorOp : uint8_t
{
    kVectorMove  = 0,   // one point
    kVectorLine  = 1,   // one point
    kVectorCubic = 2,   // two controls, then the end: three points
    kVectorClose = 3,   // none
};

// One shape of an icon.
struct VectorPath
{
    const uint8_t* ops;
    const float*   pts;
    uint16_t       n_ops;
    uint32_t       fill;          // 0xAABBGGRR; alpha 0 is not filled
    uint32_t       stroke;        // likewise
    float          stroke_width;  // in the icon's units
    float          miter_limit;
    uint8_t        cap;           // 0 butt, 1 square, 2 round: dil::Cap
    uint8_t        join;          // 0 miter, 1 bevel, 2 round: dil::Join
    uint8_t        even_odd;      // the fill rule
};

// A whole icon. `name` is the path it was compiled from, relative to the .dil
// that names it or to the directory ICONS gave, and is what a source is looked
// up by.
struct VectorIcon
{
    const char*       name;
    float             vb_x, vb_y, vb_w, vb_h;   // the viewBox
    float             width, height;            // its size in dp when nothing else says
    const VectorPath* paths;
    uint16_t          n_paths;
};

// The icon named `name`, or null. In dil_image.cpp, which is where an Image
// asks, so that asking costs an app that has no icons nothing but the lookup.
const VectorIcon* find_vector_icon(const char* name);

struct Ctx;
struct Rect;

// What draws an icon: `full` is where its viewBox lands on the screen, in
// pixels (which may reach past the Image's box, and is mirrored left to right
// when `mirror`), `tint` the colour that replaces the icon's own, or 0 to keep
// them. `cache` is the Image's, for whatever the painter does not want to
// build again every frame.
using VectorPaintFn = void (*)(const Ctx& c, const VectorIcon& icon, const Rect& full,
                               bool mirror, uint32_t tint, std::shared_ptr<void>& cache);

namespace detail {
// dil_image.cpp's: what install_vector_icons() hands over, and takes back.
void add_vector_icons(const VectorIcon* const* icons, int count, VectorPaintFn paint);
void remove_vector_icons(const VectorIcon* const* icons, int count);
} // namespace detail

// Makes `icons` findable by name and installs the painter. Defined in
// dil_vicon.cpp: naming this is what links it.
void install_vector_icons(const VectorIcon* const* icons, int count);

// What generated code holds at file scope, so that an icon is registered as
// the program starts, before any screen asks for one. Taken back when it goes
// out of scope, which is what keeps the preview's registry from pointing into a
// screen library it has unloaded.
struct VectorIconInstaller
{
    VectorIconInstaller(const VectorIcon* const* icons, int count) : icons_(icons), count_(count)
    {
        install_vector_icons(icons, count);
    }
    ~VectorIconInstaller() { detail::remove_vector_icons(icons_, count_); }

    VectorIconInstaller(const VectorIconInstaller&)            = delete;
    VectorIconInstaller& operator=(const VectorIconInstaller&) = delete;

private:
    const VectorIcon* const* icons_;
    int                      count_;
};

} // namespace dil
