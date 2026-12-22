// DIL - the three elements that are about fonts rather than made of them:
// FontLoader, TextMetrics and FontMetrics.
//
// None of them is in the picture -- each is `no_layout`, like Timer -- so a
// screen that uses none links none of this.

#include "dil/runtime/dil.h"
#include "dil/runtime/dil_case.h"
#include "dil/runtime/dil_log.h"

#include <stdio.h>

#ifdef __ANDROID__
#include <android/log.h>
#endif

namespace dil {

//-----------------------------------------------------------------------------
// FontLoader
//-----------------------------------------------------------------------------
//
// Reads a .ttf out of the APK's assets, or off the disk in the preview, and
// registers it under the family it calls itself -- or under the one the screen
// gives, which is what a file with an unhelpful internal name needs.

FontLoader::~FontLoader()
{
    forget_unreached(this);
}

void FontLoader::set_source(const std::string& s)
{
    if (s == source_)
        return;
    source_ = s;
    loaded_ = false;
    status_ = Status::Null;
    name_.clear();
    face_ = nullptr;
    // Loaded in a tick, which a FontLoader in a hidden item is not given.
    if (!source_.empty())
        tick_if_unreached(this, [](Item& it, const Ctx& c) { static_cast<FontLoader&>(it).tick(c); });
}

void FontLoader::tick(const Ctx&)
{
    if (loaded_ || source_.empty())
        return;
    loaded_ = true;

    // An asset first, which is where a font shipped with the app lives; then a
    // path, so a screen can name one the device already has.
    // Remembered under the asset's name, so a FontLoader made again -- in a
    // delegate, behind a Loader -- gets the face the first one loaded rather
    // than another copy of the font that is never freed.
    const std::string asset_key = "asset:" + source_;
    std::vector<uint8_t> bytes;
    if (font::Face* known = font::find_named(asset_key.c_str()))
    {
        face_ = known;
    }
    else if (read_asset(source_.c_str(), bytes) && !bytes.empty())
    {
        // Copied: the vector goes away at the end of this function.
        face_ = font::load_named(asset_key.c_str(), bytes.data(), bytes.size());
    }
    else
    {
        face_ = font::load_file(source_.c_str());
    }

    if (!face_)
    {
        status_ = Status::Error;
        return;
    }

    name_ = family.empty() ? font::family_name(face_) : family;
    if (name_.empty())
        name_ = source_;   // nothing better to call it than where it came from

    font::register_face(name_.c_str(), weight > 0 ? weight : font::WeightNormal,
                        italic, face_);
    status_ = Status::Ready;
}

//-----------------------------------------------------------------------------
// FontMetrics
//-----------------------------------------------------------------------------

font::Style FontHolder::style(float px_scale) const
{
    const font::Selected sel =
        font::select(font::text_family(font_family, app_font),
                     font_bold ? font::WeightBold : font_weight, font_italic);
    font::Style s;
    s.face        = sel.face;
    s.fake_bold   = sel.fake_bold;
    s.fake_italic = sel.fake_italic;
    s.px          = font::text_px(pixel_size, app_font);
    (void)px_scale;
    return s;
}

void FontMetrics::tick(const Ctx& c)
{
    const font::Style s = style(c.scale);
    const float dp = c.scale > 0.0f ? c.scale : 1.0f;

    // Reported in dp, like every other number a screen reads back.
    ascent_       = font::ascent(s.face, s.px) / dp;
    descent_      = -font::descent(s.face, s.px) / dp;
    line_spacing_ = font::line_height(s.face, s.px) / dp;
    height_       = ascent_ + descent_;

    // averageCharacterWidth is the advance of 'x' for a proportional face,
    // which is close enough to the mean to be what anyone lays a grid out on.
    average_width_ = font::advance(s.face, U'x', s.px) / dp;
}

//-----------------------------------------------------------------------------
// TextMetrics
//-----------------------------------------------------------------------------

void TextMetrics::tick(const Ctx& c)
{
    font::Style s = style(c.scale);
    const float dp = c.scale > 0.0f ? c.scale : 1.0f;
    s.letter_spacing = letter_spacing;
    s.small_caps     = capitalization == Capitalization::SmallCaps;
    // In the case it is shown in, as Text::cased() makes it.
    const std::string shown = capitalization == Capitalization::AllUppercase ? ucase::upper(text)
                            : capitalization == Capitalization::AllLowercase ? ucase::lower(text)
                            : capitalization == Capitalization::Capitalize   ? ucase::capitalize(text)
                                                                             : text;

    // elide_width arrives in px, like every other length a screen writes.
    font::Layout lay;
    font::lay_out(lay, s, shown.c_str(), shown.c_str() + shown.size(), elide_width,
                  font::Wrap::None, 0, elide);

    width_     = lay.w / dp;
    height_    = lay.h / dp;
    lines_     = (int)lay.lines.size();
    truncated_ = lay.truncated;
}

//-----------------------------------------------------------------------------
// Bundled fonts (FONTS in dil_android_app)
//-----------------------------------------------------------------------------

namespace {

struct Bundled
{
    std::vector<BundledFont> fonts;
    size_t                   loaded = 0;   // how many of `fonts` are registered
};

Bundled& bundled()
{
    static Bundled b;
    return b;
}

// Under the name a FontLoader of the same asset would use, so the two share one
// face rather than holding two copies of the font.
font::Face* open_bundled(const BundledFont& bf)
{
    const std::string key = std::string("asset:") + bf.asset;
    if (font::Face* known = font::find_named(key.c_str()))
        return known;
#ifndef __ANDROID__
    if (bf.file && *bf.file)
        if (font::Face* f = font::load_file(bf.file))
            return f;
#endif
    const void* data = nullptr;
    size_t      size = 0;
    if (!map_asset(bf.asset, &data, &size) || !data || !size)
        return nullptr;
    // Borrowed: map_asset's bytes live as long as the process does.
    return font::load_named(key.c_str(), data, size, false);
}

} // namespace

void add_bundled_fonts(const BundledFont* fonts, int count)
{
    Bundled& b = bundled();
    for (int i = 0; i < count; ++i)
    {
        // The same table can come twice -- the preview's reloaded screens
        // carry it again -- and is registered once.
        bool seen = false;
        for (const BundledFont& have : b.fonts)
            if (std::string(have.asset) == fonts[i].asset)
                seen = true;
        if (!seen)
            b.fonts.push_back(fonts[i]);
    }
}

void load_bundled_fonts()
{
    Bundled& b = bundled();
    for (; b.loaded < b.fonts.size(); ++b.loaded)
    {
        const BundledFont& bf = b.fonts[b.loaded];
        font::Face* face = open_bundled(bf);
        if (!face)
        {
            ::dil::log_error("dil", "bundled font %s could not be read", bf.asset);
            continue;
        }
        int  weight = font::WeightNormal;
        bool italic = false;
        font::face_style(face, &weight, &italic);
        const std::string family =
            (bf.family && *bf.family) ? std::string(bf.family) : font::typographic_family(face);
        font::register_face(family.empty() ? bf.asset : family.c_str(), weight, italic, face);
    }
}

} // namespace dil
