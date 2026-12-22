// DIL - the colour matrix: what Layer.Brightness, Contrast,
// Colorize, Saturation, Desaturate, ColorOverlay and Gamma, and MultiEffect's
// brightness, contrast, saturation and colorization, each come down to.
//
// Three rows of four -- r, g and b out of straight r, g, b and 1 -- and the
// exponent the result is raised to, which is all the ColorMatrix variant
// (dil_variant_glsl.h's kColorMatrix) reads: uP0..uP2 the rows, uP3.x the
// exponent. Effects in a row compose into one matrix, so a MultiEffect's
// colour is one draw however many of its numbers are set.
//
// Inline and header-only: nothing here is linked by an app that writes none
// of these effects.
#pragma once

#include "dil/render/dil_draw.h"

#include <algorithm>

namespace dil {

struct ColorMatrix
{
    float m[12] = { 1, 0, 0, 0,
                    0, 1, 0, 0,
                    0, 0, 1, 0 };
    float inv_gamma = 1.0f;

    // `next` applied after this one. A gamma is only ever last (Layer.Gamma is
    // an effect of its own), so the exponents simply multiply.
    ColorMatrix then(const ColorMatrix& next) const
    {
        ColorMatrix r;
        for (int i = 0; i < 3; ++i)
        {
            for (int j = 0; j < 4; ++j)
            {
                float v = j == 3 ? next.m[i * 4 + 3] : 0.0f;
                for (int k = 0; k < 3; ++k)
                    v += next.m[i * 4 + k] * m[k * 4 + j];
                r.m[i * 4 + j] = v;
            }
        }
        r.inv_gamma = inv_gamma * next.inv_gamma;
        return r;
    }

    // The variant's 64 bytes.
    VariantParams params() const
    {
        VariantParams vp;
        for (int i = 0; i < 12; ++i)
            vp.p[i] = m[i];
        vp.p[12] = inv_gamma;
        return vp;
    }
};

namespace color_matrix {

// c * k + o on every channel.
inline ColorMatrix scale_offset(float k, float o)
{
    ColorMatrix r;
    for (int i = 0; i < 3; ++i)
    {
        r.m[i * 4 + i] = k;
        r.m[i * 4 + 3] = o;
    }
    return r;
}

// Every channel mixed towards `w` . c by `t`: grey at t = 1, the colour at
// t = 0, past it for t < 0 (more saturated).
inline ColorMatrix towards_grey(const float w[3], float t)
{
    ColorMatrix r;
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j)
            r.m[i * 4 + j] = (i == j ? 1.0f - t : 0.0f) + t * w[j];
    return r;
}

inline const float* rec709() { static const float w[3] = { 0.2126f, 0.7152f, 0.0722f }; return w; }
inline const float* rec601() { static const float w[3] = { 0.299f, 0.587f, 0.114f }; return w; }

// Straight RGBA, 0..1, out of the draw list's uint32: red in the low byte,
// alpha in the high one.
inline void unpack(uint32_t c, float out[4])
{
    out[0] = (float)(c & 0xFFu) / 255.0f;
    out[1] = (float)((c >> 8) & 0xFFu) / 255.0f;
    out[2] = (float)((c >> 16) & 0xFFu) / 255.0f;
    out[3] = (float)((c >> 24) & 0xFFu) / 255.0f;
}

// Layer.Brightness: -1 black, 0 unchanged, 1 white -- mixed towards them.
inline ColorMatrix brightness(float a)
{
    a = a < -1.0f ? -1.0f : (a > 1.0f ? 1.0f : a);
    return a >= 0.0f ? scale_offset(1.0f - a, a) : scale_offset(1.0f + a, 0.0f);
}

// Layer.Contrast: CSS Filter Effects' contrast() of 1 + a, a gain about mid
// grey. -1 is flat grey, 0 unchanged, 1 twice as steep.
inline ColorMatrix contrast(float a)
{
    const float gain = 1.0f + std::min(std::max(a, -1.0f), 1.0f);
    return scale_offset(gain, 0.5f - 0.5f * gain);
}

// Layer.Colorize: the hue `col`, keeping each pixel's lightness, by `a`.
inline ColorMatrix colorize(uint32_t col, float a)
{
    float c[4];
    unpack(col, c);
    const float* w = rec709();
    ColorMatrix r;
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j)
            r.m[i * 4 + j] = (i == j ? 1.0f - a : 0.0f) + a * 2.0f * c[i] * w[j];
    return r;
}

// Layer.Saturation and MultiEffect.saturation: -1 grey, 0 unchanged, 1 twice
// as saturated.
inline ColorMatrix saturation(float s) { return towards_grey(rec601(), -s); }

// Layer.Desaturate : 0 unchanged, 1 grey -- the plain
// average of the three, as desaturate.frag takes it.
inline ColorMatrix desaturate(float d)
{
    static const float avg[3] = { 1.0f / 3.0f, 1.0f / 3.0f, 1.0f / 3.0f };
    return towards_grey(avg, d);
}

// Layer.ColorOverlay: every pixel `col`, by `col`'s own alpha.
inline ColorMatrix overlay(uint32_t col)
{
    float c[4];
    unpack(col, c);
    ColorMatrix r = scale_offset(1.0f - c[3], 0.0f);
    for (int i = 0; i < 3; ++i)
        r.m[i * 4 + 3] = c[i] * c[3];
    return r;
}

// Layer.Gamma : raised to 1/gamma.
inline ColorMatrix gamma(float g)
{
    ColorMatrix r;
    r.inv_gamma = g > 0.0001f ? 1.0f / g : 10000.0f;
    return r;
}

// MultiEffect's colour as one matrix: contrast, as above; `brightness` added;
// colorization towards the grey level tinted by the colour, by `colorization`
// times the colour's own alpha; then CSS Filter Effects' saturate() of
// 1 + saturation.
inline ColorMatrix multi(float brightness_, float contrast_, float saturation_, float colorization,
                         uint32_t colorization_color)
{
    static const float luma[3] = { 0.213f, 0.715f, 0.072f };   // saturate()'s
    float tint[4];
    unpack(colorization_color, tint);
    const float k = std::min(std::max(colorization * tint[3], 0.0f), 1.0f);

    ColorMatrix tinted;
    for (int row = 0; row < 3; ++row)
        for (int col = 0; col < 3; ++col)
            tinted.m[row * 4 + col] = (row == col ? 1.0f - k : 0.0f) + k * tint[row] * luma[col];

    return contrast(contrast_).then(scale_offset(1.0f, brightness_)).then(tinted).then(
        towards_grey(luma, -std::max(saturation_, -1.0f)));
}

} // namespace color_matrix
} // namespace dil
