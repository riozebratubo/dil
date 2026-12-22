// DIL - RectangularGlow. Included from dil.h, after Item.
//
// A soft glow around a rounded rectangle: an item whose box is the shape the
// glow is cast by, and which paints outside it.
//
//     RectangularGlow {
//         width: 120; height: 48
//         glowRadius: 8          // how far the glow reaches past the box, dp
//         spread: 0.2            // 0..1: how much of it stays strong near the edge
//         cornerRadius: 24       // of the shape casting it; default is glowRadius
//         color: "#00000033"
//     }
//
// It reaches glowRadius plus the corner radius past the box. It is drawn by
// nine rectangles from a small table (dil_glow.cpp): into the draw list like
// any other shape, with no layer. A screen with no RectangularGlow links none
// of it.
#pragma once

namespace dil {

// Set while a popup draws into a window of its own that has no see-through
// room round it (PopupHost::see_through false: macOS, X11): every glow is
// left out then. The window is the card's size, so all a glow could show is
// the dark corners round the card's rounded ones -- a square shadow behind a
// round menu -- and AppKit casts the window's real shadow from what is drawn.
inline bool& glows_off()
{
    static bool off = false;
    return off;
}

class RectangularGlow : public Item
{
public:
    // Lengths, in px once dilc has scaled them.
    float glow_radius   = 0.0f;
    float corner_radius = -1.0f;   // < 0: the same as glow_radius
    float spread        = 0.0f;
    Color color         = Color::rgba(255, 255, 255, 255);

    void paint(const Ctx& c) override;
    float paint_outset() const override;

protected:
    // Nothing: it is a glow around a box somebody else sized. Give it a width
    // and a height.
    Size measure_content(const Ctx&, Constraints) override { return { 0.0f, 0.0f }; }

private:
    float reach() const;
};

} // namespace dil
