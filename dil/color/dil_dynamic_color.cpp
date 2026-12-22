// dil::color -- see dil_dynamic_color.h.
//
// Most of this file is a translation of Google's Material Color Utilities,
// Java edition (tools/materialyou/mcu/java: dynamiccolor/DynamicColor.java,
// DynamicScheme.java, ColorSpec2021.java, ColorSpec2025.java, ContrastCurve.java,
// ToneDeltaPair.java and palettes/TonalPalette.java), Apache License 2.0 (see
// dil/third_party/NOTICE). It keeps the Java names -- primaryContainer(),
// getTone(), extendSpecVersion() -- and the Java order, so that it can be read
// side by side with upstream and kept in step with it. What differs:
//
// - DynamicColor is shared by pointer, Java's nulls are empty std::functions,
//   null pointers and empty optionals, and nothing throws.
// - No per-colour Hct cache: a scheme is made once and every role read from it.
// - ColorSpec2026 is not here: the spec stops at 2025, which is what the
//   Material You style asked for (memory: dil-materialyou-decisions).
// - CMF variant (a multi-colour one for devices) is not here.
//
// tools/materialyou/scheme-check.ps1 compares every role of every variant,
// both modes, five contrast levels and both specs against the Java library
// for a spread of seeds.

#include "dil/color/dil_dynamic_color.h"
#include "dil/runtime/dil_ascii.h"

#include <cctype>
#include <cmath>
#include <cstring>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "dil/runtime/dil_screen.h"
#include "dil/third_party/mcu/cam/hct.h"
#include "dil/third_party/mcu/contrast/contrast.h"
#include "dil/third_party/mcu/dislike/dislike.h"
#include "dil/third_party/mcu/temperature/temperature_cache.h"
#include "dil/third_party/mcu/utils/utils.h"

namespace dil {
namespace color {

namespace {

namespace mcu = material_color_utilities;
using mcu::Hct;

//-----------------------------------------------------------------------------
// Small helpers: MathUtils and Hct's hue tests
//-----------------------------------------------------------------------------

// MathUtils.clampDouble(min, max, input), argument order and all.
double clampDouble(double min, double max, double input)
{
    if (input < min)
        return min;
    if (input > max)
        return max;
    return input;
}

double lerp(double start, double stop, double amount) { return (1.0 - amount) * start + amount * stop; }

// Java's Math.round(double) for the non-negative numbers it is used on here.
long long javaRound(double x) { return (long long)std::floor(x + 0.5); }

bool isBlue(double hue) { return hue >= 250 && hue < 270; }
bool isYellow(double hue) { return hue >= 105 && hue < 125; }
bool isCyan(double hue) { return hue >= 170 && hue < 207; }

//-----------------------------------------------------------------------------
// TonalPalette
//-----------------------------------------------------------------------------

class TonalPalette
{
public:
    static std::shared_ptr<const TonalPalette> fromHct(const Hct& hct)
    {
        return std::shared_ptr<const TonalPalette>(
            new TonalPalette(hct.get_hue(), hct.get_chroma(), hct));
    }

    static std::shared_ptr<const TonalPalette> fromHueAndChroma(double hue, double chroma)
    {
        const Hct keyColor = KeyColor(hue, chroma).create();
        return std::shared_ptr<const TonalPalette>(new TonalPalette(hue, chroma, keyColor));
    }

    uint32_t tone(int t) const
    {
        auto it = cache_.find(t);
        if (it != cache_.end())
            return it->second;
        uint32_t color;
        if (t == 99 && isYellow(hue_))
            color = averageArgb(tone(98), tone(100));
        else
            color = Hct(hue_, chroma_, t).ToInt();
        cache_[t] = color;
        return color;
    }

    Hct getHct(double t) const
    {
        if (t == 99.0 && isYellow(hue_))
            return Hct(tone(99));
        return Hct(hue_, chroma_, t);
    }

    double getChroma() const { return chroma_; }
    double getHue() const { return hue_; }
    const Hct& getKeyColor() const { return keyColor_; }

private:
    TonalPalette(double hue, double chroma, const Hct& keyColor)
        : hue_(hue), chroma_(chroma), keyColor_(keyColor)
    {
    }

    static uint32_t averageArgb(uint32_t argb1, uint32_t argb2)
    {
        const int red1 = (argb1 >> 16) & 0xff, green1 = (argb1 >> 8) & 0xff, blue1 = argb1 & 0xff;
        const int red2 = (argb2 >> 16) & 0xff, green2 = (argb2 >> 8) & 0xff, blue2 = argb2 & 0xff;
        // Math.round(float): floor(x + 0.5f).
        const int red   = (int)std::floor((red1 + red2) / 2.0f + 0.5f);
        const int green = (int)std::floor((green1 + green2) / 2.0f + 0.5f);
        const int blue  = (int)std::floor((blue1 + blue2) / 2.0f + 0.5f);
        return 0xFF000000u | (uint32_t)(red & 255) << 16 | (uint32_t)(green & 255) << 8 |
               (uint32_t)(blue & 255);
    }

    // The key colour: the tone nearest 50 at which the hue can carry the
    // requested chroma, found by a binary search on tone.
    class KeyColor
    {
    public:
        KeyColor(double hue, double requestedChroma) : hue_(hue), requestedChroma_(requestedChroma) {}

        Hct create()
        {
            const int    pivotTone    = 50;
            const int    toneStepSize = 1;
            const double epsilon      = 0.01;

            int lowerTone = 0;
            int upperTone = 100;
            while (lowerTone < upperTone)
            {
                const int  midTone          = (lowerTone + upperTone) / 2;
                const bool isAscending      = maxChroma(midTone) < maxChroma(midTone + toneStepSize);
                const bool sufficientChroma = maxChroma(midTone) >= requestedChroma_ - epsilon;

                if (sufficientChroma)
                {
                    if (std::abs(lowerTone - pivotTone) < std::abs(upperTone - pivotTone))
                        upperTone = midTone;
                    else
                    {
                        if (lowerTone == midTone)
                            return Hct(hue_, requestedChroma_, lowerTone);
                        lowerTone = midTone;
                    }
                }
                else
                {
                    if (isAscending)
                        lowerTone = midTone + toneStepSize;
                    else
                        upperTone = midTone;
                }
            }
            return Hct(hue_, requestedChroma_, lowerTone);
        }

    private:
        double maxChroma(int tone)
        {
            auto it = chromaCache_.find(tone);
            if (it != chromaCache_.end())
                return it->second;
            const double c = Hct(hue_, kMaxChromaValue, tone).get_chroma();
            chromaCache_[tone] = c;
            return c;
        }

        static constexpr double kMaxChromaValue = 200.0;
        double                  hue_;
        double                  requestedChroma_;
        std::map<int, double>   chromaCache_;
    };

    double                           hue_;
    double                           chroma_;
    Hct                              keyColor_;
    mutable std::map<int, uint32_t>  cache_;
};

using PalettePtr = std::shared_ptr<const TonalPalette>;

//-----------------------------------------------------------------------------
// DynamicScheme
//-----------------------------------------------------------------------------

enum class Platform { PHONE, WATCH };

// Java's SpecVersion, by ordinal; only compareTo is used on it.
int ordinal(Spec s) { return s == Spec::Spec2025 ? 1 : 0; }

struct DynamicScheme
{
    Hct        sourceColorHct;
    Variant    variant;
    bool       isDark;
    Platform   platform;
    double     contrastLevel;
    Spec       specVersion;
    PalettePtr primaryPalette;
    PalettePtr secondaryPalette;
    PalettePtr tertiaryPalette;
    PalettePtr neutralPalette;
    PalettePtr neutralVariantPalette;
    PalettePtr errorPalette;

    DynamicScheme(const Hct& source, Variant v, bool dark, double contrast, Platform p, Spec spec,
                  PalettePtr primary, PalettePtr secondary, PalettePtr tertiary, PalettePtr neutral,
                  PalettePtr neutralVariant, PalettePtr error)
        : sourceColorHct(source), variant(v), isDark(dark), platform(p), contrastLevel(contrast),
          specVersion(maybeFallbackSpecVersion(spec, v)), primaryPalette(std::move(primary)),
          secondaryPalette(std::move(secondary)), tertiaryPalette(std::move(tertiary)),
          neutralPalette(std::move(neutral)), neutralVariantPalette(std::move(neutralVariant)),
          errorPalette(error ? std::move(error) : TonalPalette::fromHueAndChroma(25.0, 84.0))
    {
    }

    static DynamicScheme from(const DynamicScheme& other, bool isDark, double contrastLevel)
    {
        return DynamicScheme(other.sourceColorHct, other.variant, isDark, contrastLevel,
                             other.platform, other.specVersion, other.primaryPalette,
                             other.secondaryPalette, other.tertiaryPalette, other.neutralPalette,
                             other.neutralVariantPalette, other.errorPalette);
    }

    static Spec maybeFallbackSpecVersion(Spec specVersion, Variant variant)
    {
        if (variant == Variant::Expressive || variant == Variant::Vibrant ||
            variant == Variant::TonalSpot || variant == Variant::Neutral)
            return specVersion;
        return Spec::Spec2021;
    }

    static double getPiecewiseValue(const Hct& sourceColorHct, const std::vector<double>& hueBreakpoints,
                                    const std::vector<double>& hues)
    {
        const int size = (int)std::min(hueBreakpoints.size() - 1, hues.size());
        const double sourceHue = sourceColorHct.get_hue();
        for (int i = 0; i < size; i++)
            if (sourceHue >= hueBreakpoints[i] && sourceHue < hueBreakpoints[i + 1])
                return mcu::SanitizeDegreesDouble(hues[i]);
        return sourceHue;
    }

    static double getRotatedHue(const Hct& sourceColorHct, const std::vector<double>& hueBreakpoints,
                                const std::vector<double>& rotations)
    {
        double rotation = getPiecewiseValue(sourceColorHct, hueBreakpoints, rotations);
        if (std::min(hueBreakpoints.size() - 1, rotations.size()) <= 0)
            rotation = 0;
        return mcu::SanitizeDegreesDouble(sourceColorHct.get_hue() + rotation);
    }
};

//-----------------------------------------------------------------------------
// ContrastCurve, TonePolarity, ToneDeltaPair
//-----------------------------------------------------------------------------

struct ContrastCurve
{
    double low, normal, medium, high;

    double get(double contrastLevel) const
    {
        if (contrastLevel <= -1.0)
            return low;
        else if (contrastLevel < 0.0)
            return lerp(low, normal, (contrastLevel - -1) / 1);
        else if (contrastLevel < 0.5)
            return lerp(normal, medium, (contrastLevel - 0) / 0.5);
        else if (contrastLevel < 1.0)
            return lerp(medium, high, (contrastLevel - 0.5) / 0.5);
        return high;
    }
};

enum class TonePolarity { DARKER, LIGHTER, RELATIVE_DARKER, RELATIVE_LIGHTER, NEARER, FARTHER };
enum class DeltaConstraint { EXACT, NEARER, FARTHER };

struct DynamicColor;
using ColorPtr = std::shared_ptr<const DynamicColor>;

struct ToneDeltaPair
{
    ColorPtr        roleA;
    ColorPtr        roleB;
    double          delta;
    TonePolarity    polarity;
    bool            stayTogether;
    DeltaConstraint constraint;

    // ToneDeltaPair(a, b, delta, polarity, stayTogether)
    ToneDeltaPair(ColorPtr a, ColorPtr b, double d, TonePolarity p, bool stay)
        : roleA(std::move(a)), roleB(std::move(b)), delta(d), polarity(p), stayTogether(stay),
          constraint(DeltaConstraint::EXACT)
    {
    }
    // ToneDeltaPair(a, b, delta, polarity, constraint)
    ToneDeltaPair(ColorPtr a, ColorPtr b, double d, TonePolarity p, DeltaConstraint c)
        : roleA(std::move(a)), roleB(std::move(b)), delta(d), polarity(p), stayTogether(true),
          constraint(c)
    {
    }
};

//-----------------------------------------------------------------------------
// DynamicColor
//-----------------------------------------------------------------------------

template <class T>
using Fn = std::function<T(const DynamicScheme&)>;

using OptCurve  = std::optional<ContrastCurve>;
using OptPair   = std::optional<ToneDeltaPair>;
using OptDouble = std::optional<double>;

struct DynamicColor
{
    std::string                name;
    Fn<const TonalPalette*>    palette;
    Fn<double>                 tone;
    bool                       isBackground = false;
    Fn<double>                 chromaMultiplier;   // empty: null
    Fn<ColorPtr>               background;         // empty: null
    Fn<ColorPtr>               secondBackground;   // empty: null
    Fn<OptCurve>               contrastCurve;      // empty: null
    Fn<OptPair>                toneDeltaPair;      // empty: null
    Fn<OptDouble>              opacity;            // empty: null

    uint32_t getArgb(const DynamicScheme& scheme) const;
    Hct      getHct(const DynamicScheme& scheme) const;
    double   getTone(const DynamicScheme& scheme) const;

    static double foregroundTone(double bgTone, double ratio)
    {
        const double lighterTone  = mcu::LighterUnsafe(bgTone, ratio);
        const double darkerTone   = mcu::DarkerUnsafe(bgTone, ratio);
        const double lighterRatio = mcu::RatioOfTones(lighterTone, bgTone);
        const double darkerRatio  = mcu::RatioOfTones(darkerTone, bgTone);
        const bool   preferLighter = tonePrefersLightForeground(bgTone);

        if (preferLighter)
        {
            const bool negligibleDifference = std::abs(lighterRatio - darkerRatio) < 0.1 &&
                                              lighterRatio < ratio && darkerRatio < ratio;
            if (lighterRatio >= ratio || lighterRatio >= darkerRatio || negligibleDifference)
                return lighterTone;
            return darkerTone;
        }
        return darkerRatio >= ratio || darkerRatio >= lighterRatio ? darkerTone : lighterTone;
    }

    static bool tonePrefersLightForeground(double tone) { return javaRound(tone) < 60; }
    static bool toneAllowsLightForeground(double tone) { return javaRound(tone) <= 49; }

    static Fn<double> getInitialToneFromBackground(const Fn<ColorPtr>& background)
    {
        if (!background)
            return [](const DynamicScheme&) { return 50.0; };
        return [background](const DynamicScheme& s) {
            ColorPtr bg = background(s);
            return bg ? bg->getTone(s) : 50.0;
        };
    }
};

// DynamicColor.Builder.
class Builder
{
public:
    Builder() = default;
    explicit Builder(const DynamicColor& from) : c_(from) {}

    Builder& setName(const std::string& n) { c_.name = n; return *this; }
    Builder& setPalette(Fn<const TonalPalette*> f) { c_.palette = std::move(f); return *this; }
    Builder& setTone(Fn<double> f) { c_.tone = std::move(f); return *this; }
    Builder& setIsBackground(bool b) { c_.isBackground = b; return *this; }
    Builder& setChromaMultiplier(Fn<double> f) { c_.chromaMultiplier = std::move(f); return *this; }
    Builder& setBackground(Fn<ColorPtr> f) { c_.background = std::move(f); return *this; }
    Builder& setSecondBackground(Fn<ColorPtr> f) { c_.secondBackground = std::move(f); return *this; }
    Builder& setContrastCurve(Fn<OptCurve> f) { c_.contrastCurve = std::move(f); return *this; }
    Builder& setToneDeltaPair(Fn<OptPair> f) { c_.toneDeltaPair = std::move(f); return *this; }
    Builder& setOpacity(Fn<OptDouble> f) { c_.opacity = std::move(f); return *this; }

    // A colour that is this one before `specVersion` and `extended` from it on.
    Builder extendSpecVersion(Spec specVersion, const ColorPtr& extendedColor) const
    {
        const DynamicColor base = c_;
        const ColorPtr     ext  = extendedColor;
        const int          v    = ordinal(specVersion);
        Builder b;
        b.setName(base.name);
        b.setIsBackground(base.isBackground);
        b.setPalette([base, ext, v](const DynamicScheme& s) -> const TonalPalette* {
            const auto& f = ordinal(s.specVersion) >= v ? ext->palette : base.palette;
            return f ? f(s) : nullptr;
        });
        b.setTone([base, ext, v](const DynamicScheme& s) -> double {
            const auto& f = ordinal(s.specVersion) >= v ? ext->tone : base.tone;
            return f ? f(s) : 0.0;
        });
        b.setChromaMultiplier([base, ext, v](const DynamicScheme& s) -> double {
            const auto& f = ordinal(s.specVersion) >= v ? ext->chromaMultiplier : base.chromaMultiplier;
            return f ? f(s) : 1.0;
        });
        b.setBackground([base, ext, v](const DynamicScheme& s) -> ColorPtr {
            const auto& f = ordinal(s.specVersion) >= v ? ext->background : base.background;
            return f ? f(s) : nullptr;
        });
        b.setSecondBackground([base, ext, v](const DynamicScheme& s) -> ColorPtr {
            const auto& f = ordinal(s.specVersion) >= v ? ext->secondBackground : base.secondBackground;
            return f ? f(s) : nullptr;
        });
        b.setContrastCurve([base, ext, v](const DynamicScheme& s) -> OptCurve {
            const auto& f = ordinal(s.specVersion) >= v ? ext->contrastCurve : base.contrastCurve;
            return f ? f(s) : OptCurve();
        });
        b.setToneDeltaPair([base, ext, v](const DynamicScheme& s) -> OptPair {
            const auto& f = ordinal(s.specVersion) >= v ? ext->toneDeltaPair : base.toneDeltaPair;
            return f ? f(s) : OptPair();
        });
        b.setOpacity([base, ext, v](const DynamicScheme& s) -> OptDouble {
            const auto& f = ordinal(s.specVersion) >= v ? ext->opacity : base.opacity;
            return f ? f(s) : OptDouble();
        });
        return b;
    }

    ColorPtr build() const
    {
        DynamicColor out = c_;
        if (!out.tone)
            out.tone = DynamicColor::getInitialToneFromBackground(out.background);
        return std::make_shared<const DynamicColor>(std::move(out));
    }

private:
    DynamicColor c_;
};

Builder toBuilder(const ColorPtr& c) { return Builder(*c); }

// Shorthands for the lambdas below.
Fn<OptCurve> curve(double low, double normal, double medium, double high)
{
    const ContrastCurve cc{ low, normal, medium, high };
    return [cc](const DynamicScheme&) { return OptCurve(cc); };
}

//-----------------------------------------------------------------------------
// ColorSpec2021
//-----------------------------------------------------------------------------

class ColorSpec2021
{
public:
    virtual ~ColorSpec2021() = default;

    // ---- main palettes' key colours --------------------------------------------

    virtual ColorPtr primaryPaletteKeyColor() const
    {
        return Builder()
            .setName("primary_palette_key_color")
            .setPalette([](const DynamicScheme& s) { return s.primaryPalette.get(); })
            .setTone([](const DynamicScheme& s) { return s.primaryPalette->getKeyColor().get_tone(); })
            .build();
    }

    virtual ColorPtr secondaryPaletteKeyColor() const
    {
        return Builder()
            .setName("secondary_palette_key_color")
            .setPalette([](const DynamicScheme& s) { return s.secondaryPalette.get(); })
            .setTone([](const DynamicScheme& s) { return s.secondaryPalette->getKeyColor().get_tone(); })
            .build();
    }

    virtual ColorPtr tertiaryPaletteKeyColor() const
    {
        return Builder()
            .setName("tertiary_palette_key_color")
            .setPalette([](const DynamicScheme& s) { return s.tertiaryPalette.get(); })
            .setTone([](const DynamicScheme& s) { return s.tertiaryPalette->getKeyColor().get_tone(); })
            .build();
    }

    virtual ColorPtr neutralPaletteKeyColor() const
    {
        return Builder()
            .setName("neutral_palette_key_color")
            .setPalette([](const DynamicScheme& s) { return s.neutralPalette.get(); })
            .setTone([](const DynamicScheme& s) { return s.neutralPalette->getKeyColor().get_tone(); })
            .build();
    }

    virtual ColorPtr neutralVariantPaletteKeyColor() const
    {
        return Builder()
            .setName("neutral_variant_palette_key_color")
            .setPalette([](const DynamicScheme& s) { return s.neutralVariantPalette.get(); })
            .setTone([](const DynamicScheme& s) {
                return s.neutralVariantPalette->getKeyColor().get_tone();
            })
            .build();
    }

    virtual ColorPtr errorPaletteKeyColor() const
    {
        return Builder()
            .setName("error_palette_key_color")
            .setPalette([](const DynamicScheme& s) { return s.errorPalette.get(); })
            .setTone([](const DynamicScheme& s) { return s.errorPalette->getKeyColor().get_tone(); })
            .build();
    }

    // ---- surfaces ----------------------------------------------------------------

    virtual ColorPtr background() const
    {
        return Builder()
            .setName("background")
            .setPalette(neutral())
            .setTone([](const DynamicScheme& s) { return s.isDark ? 6.0 : 98.0; })
            .setIsBackground(true)
            .build();
    }

    virtual ColorPtr onBackground() const
    {
        return Builder()
            .setName("on_background")
            .setPalette(neutral())
            .setTone([](const DynamicScheme& s) { return s.isDark ? 90.0 : 10.0; })
            .setBackground([this](const DynamicScheme&) { return background(); })
            .setContrastCurve(curve(3.0, 3.0, 4.5, 7.0))
            .build();
    }

    virtual ColorPtr surface() const
    {
        return Builder()
            .setName("surface")
            .setPalette(neutral())
            .setTone([](const DynamicScheme& s) { return s.isDark ? 6.0 : 98.0; })
            .setIsBackground(true)
            .build();
    }

    virtual ColorPtr surfaceDim() const
    {
        return Builder()
            .setName("surface_dim")
            .setPalette(neutral())
            .setTone([](const DynamicScheme& s) {
                return s.isDark ? 6.0 : ContrastCurve{ 87.0, 87.0, 80.0, 75.0 }.get(s.contrastLevel);
            })
            .setIsBackground(true)
            .build();
    }

    virtual ColorPtr surfaceBright() const
    {
        return Builder()
            .setName("surface_bright")
            .setPalette(neutral())
            .setTone([](const DynamicScheme& s) {
                return s.isDark ? ContrastCurve{ 24.0, 24.0, 29.0, 34.0 }.get(s.contrastLevel) : 98.0;
            })
            .setIsBackground(true)
            .build();
    }

    virtual ColorPtr surfaceContainerLowest() const
    {
        return Builder()
            .setName("surface_container_lowest")
            .setPalette(neutral())
            .setTone([](const DynamicScheme& s) {
                return s.isDark ? ContrastCurve{ 4.0, 4.0, 2.0, 0.0 }.get(s.contrastLevel) : 100.0;
            })
            .setIsBackground(true)
            .build();
    }

    virtual ColorPtr surfaceContainerLow() const
    {
        return Builder()
            .setName("surface_container_low")
            .setPalette(neutral())
            .setTone([](const DynamicScheme& s) {
                return s.isDark ? ContrastCurve{ 10.0, 10.0, 11.0, 12.0 }.get(s.contrastLevel)
                                : ContrastCurve{ 96.0, 96.0, 96.0, 95.0 }.get(s.contrastLevel);
            })
            .setIsBackground(true)
            .build();
    }

    virtual ColorPtr surfaceContainer() const
    {
        return Builder()
            .setName("surface_container")
            .setPalette(neutral())
            .setTone([](const DynamicScheme& s) {
                return s.isDark ? ContrastCurve{ 12.0, 12.0, 16.0, 20.0 }.get(s.contrastLevel)
                                : ContrastCurve{ 94.0, 94.0, 92.0, 90.0 }.get(s.contrastLevel);
            })
            .setIsBackground(true)
            .build();
    }

    virtual ColorPtr surfaceContainerHigh() const
    {
        return Builder()
            .setName("surface_container_high")
            .setPalette(neutral())
            .setTone([](const DynamicScheme& s) {
                return s.isDark ? ContrastCurve{ 17.0, 17.0, 21.0, 25.0 }.get(s.contrastLevel)
                                : ContrastCurve{ 92.0, 92.0, 88.0, 85.0 }.get(s.contrastLevel);
            })
            .setIsBackground(true)
            .build();
    }

    virtual ColorPtr surfaceContainerHighest() const
    {
        return Builder()
            .setName("surface_container_highest")
            .setPalette(neutral())
            .setTone([](const DynamicScheme& s) {
                return s.isDark ? ContrastCurve{ 22.0, 22.0, 26.0, 30.0 }.get(s.contrastLevel)
                                : ContrastCurve{ 90.0, 90.0, 84.0, 80.0 }.get(s.contrastLevel);
            })
            .setIsBackground(true)
            .build();
    }

    virtual ColorPtr onSurface() const
    {
        return Builder()
            .setName("on_surface")
            .setPalette(neutral())
            .setTone([](const DynamicScheme& s) { return s.isDark ? 90.0 : 10.0; })
            .setBackground(highestSurfaceFn())
            .setContrastCurve(curve(4.5, 7.0, 11.0, 21.0))
            .build();
    }

    virtual ColorPtr surfaceVariant() const
    {
        return Builder()
            .setName("surface_variant")
            .setPalette(neutralVariant())
            .setTone([](const DynamicScheme& s) { return s.isDark ? 30.0 : 90.0; })
            .setIsBackground(true)
            .build();
    }

    virtual ColorPtr onSurfaceVariant() const
    {
        return Builder()
            .setName("on_surface_variant")
            .setPalette(neutralVariant())
            .setTone([](const DynamicScheme& s) { return s.isDark ? 80.0 : 30.0; })
            .setBackground(highestSurfaceFn())
            .setContrastCurve(curve(3.0, 4.5, 7.0, 11.0))
            .build();
    }

    virtual ColorPtr inverseSurface() const
    {
        return Builder()
            .setName("inverse_surface")
            .setPalette(neutral())
            .setTone([](const DynamicScheme& s) { return s.isDark ? 90.0 : 20.0; })
            .setIsBackground(true)
            .build();
    }

    virtual ColorPtr inverseOnSurface() const
    {
        return Builder()
            .setName("inverse_on_surface")
            .setPalette(neutral())
            .setTone([](const DynamicScheme& s) { return s.isDark ? 20.0 : 95.0; })
            .setBackground([this](const DynamicScheme&) { return inverseSurface(); })
            .setContrastCurve(curve(4.5, 7.0, 11.0, 21.0))
            .build();
    }

    virtual ColorPtr outline() const
    {
        return Builder()
            .setName("outline")
            .setPalette(neutralVariant())
            .setTone([](const DynamicScheme& s) { return s.isDark ? 60.0 : 50.0; })
            .setBackground(highestSurfaceFn())
            .setContrastCurve(curve(1.5, 3.0, 4.5, 7.0))
            .build();
    }

    virtual ColorPtr outlineVariant() const
    {
        return Builder()
            .setName("outline_variant")
            .setPalette(neutralVariant())
            .setTone([](const DynamicScheme& s) { return s.isDark ? 30.0 : 80.0; })
            .setBackground(highestSurfaceFn())
            .setContrastCurve(curve(1.0, 1.0, 3.0, 4.5))
            .build();
    }

    virtual ColorPtr shadow() const
    {
        return Builder()
            .setName("shadow")
            .setPalette(neutral())
            .setTone([](const DynamicScheme&) { return 0.0; })
            .build();
    }

    virtual ColorPtr scrim() const
    {
        return Builder()
            .setName("scrim")
            .setPalette(neutral())
            .setTone([](const DynamicScheme&) { return 0.0; })
            .build();
    }

    virtual ColorPtr surfaceTint() const
    {
        return Builder()
            .setName("surface_tint")
            .setPalette(primaryP())
            .setTone([](const DynamicScheme& s) { return s.isDark ? 80.0 : 40.0; })
            .setIsBackground(true)
            .build();
    }

    // ---- primary -----------------------------------------------------------------

    virtual ColorPtr primary() const
    {
        return Builder()
            .setName("primary")
            .setPalette(primaryP())
            .setTone([](const DynamicScheme& s) {
                if (isMonochrome(s))
                    return s.isDark ? 100.0 : 0.0;
                return s.isDark ? 80.0 : 40.0;
            })
            .setIsBackground(true)
            .setBackground(highestSurfaceFn())
            .setContrastCurve(curve(3.0, 4.5, 7.0, 7.0))
            .setToneDeltaPair([this](const DynamicScheme&) {
                return OptPair(ToneDeltaPair(primaryContainer(), primary(), 10.0, TonePolarity::NEARER, false));
            })
            .build();
    }

    virtual ColorPtr primaryDim() const { return nullptr; }

    virtual ColorPtr onPrimary() const
    {
        return Builder()
            .setName("on_primary")
            .setPalette(primaryP())
            .setTone([](const DynamicScheme& s) {
                if (isMonochrome(s))
                    return s.isDark ? 10.0 : 90.0;
                return s.isDark ? 20.0 : 100.0;
            })
            .setBackground([this](const DynamicScheme&) { return primary(); })
            .setContrastCurve(curve(4.5, 7.0, 11.0, 21.0))
            .build();
    }

    virtual ColorPtr primaryContainer() const
    {
        return Builder()
            .setName("primary_container")
            .setPalette(primaryP())
            .setTone([](const DynamicScheme& s) {
                if (isFidelity(s))
                    return s.sourceColorHct.get_tone();
                if (isMonochrome(s))
                    return s.isDark ? 85.0 : 25.0;
                return s.isDark ? 30.0 : 90.0;
            })
            .setIsBackground(true)
            .setBackground(highestSurfaceFn())
            .setContrastCurve(curve(1.0, 1.0, 3.0, 4.5))
            .setToneDeltaPair([this](const DynamicScheme&) {
                return OptPair(ToneDeltaPair(primaryContainer(), primary(), 10.0, TonePolarity::NEARER, false));
            })
            .build();
    }

    virtual ColorPtr onPrimaryContainer() const
    {
        return Builder()
            .setName("on_primary_container")
            .setPalette(primaryP())
            .setTone([this](const DynamicScheme& s) {
                if (isFidelity(s))
                    return DynamicColor::foregroundTone(primaryContainer()->tone(s), 4.5);
                if (isMonochrome(s))
                    return s.isDark ? 0.0 : 100.0;
                return s.isDark ? 90.0 : 30.0;
            })
            .setBackground([this](const DynamicScheme&) { return primaryContainer(); })
            .setContrastCurve(curve(3.0, 4.5, 7.0, 11.0))
            .build();
    }

    virtual ColorPtr inversePrimary() const
    {
        return Builder()
            .setName("inverse_primary")
            .setPalette(primaryP())
            .setTone([](const DynamicScheme& s) { return s.isDark ? 40.0 : 80.0; })
            .setBackground([this](const DynamicScheme&) { return inverseSurface(); })
            .setContrastCurve(curve(3.0, 4.5, 7.0, 7.0))
            .build();
    }

    // ---- secondary ---------------------------------------------------------------

    virtual ColorPtr secondary() const
    {
        return Builder()
            .setName("secondary")
            .setPalette(secondaryP())
            .setTone([](const DynamicScheme& s) { return s.isDark ? 80.0 : 40.0; })
            .setIsBackground(true)
            .setBackground(highestSurfaceFn())
            .setContrastCurve(curve(3.0, 4.5, 7.0, 7.0))
            .setToneDeltaPair([this](const DynamicScheme&) {
                return OptPair(ToneDeltaPair(secondaryContainer(), secondary(), 10.0, TonePolarity::NEARER, false));
            })
            .build();
    }

    virtual ColorPtr secondaryDim() const { return nullptr; }

    virtual ColorPtr onSecondary() const
    {
        return Builder()
            .setName("on_secondary")
            .setPalette(secondaryP())
            .setTone([](const DynamicScheme& s) {
                if (isMonochrome(s))
                    return s.isDark ? 10.0 : 100.0;
                return s.isDark ? 20.0 : 100.0;
            })
            .setBackground([this](const DynamicScheme&) { return secondary(); })
            .setContrastCurve(curve(4.5, 7.0, 11.0, 21.0))
            .build();
    }

    virtual ColorPtr secondaryContainer() const
    {
        return Builder()
            .setName("secondary_container")
            .setPalette(secondaryP())
            .setTone([](const DynamicScheme& s) {
                const double initialTone = s.isDark ? 30.0 : 90.0;
                if (isMonochrome(s))
                    return s.isDark ? 30.0 : 85.0;
                if (!isFidelity(s))
                    return initialTone;
                return findDesiredChromaByTone(s.secondaryPalette->getHue(),
                                               s.secondaryPalette->getChroma(), initialTone, !s.isDark);
            })
            .setIsBackground(true)
            .setBackground(highestSurfaceFn())
            .setContrastCurve(curve(1.0, 1.0, 3.0, 4.5))
            .setToneDeltaPair([this](const DynamicScheme&) {
                return OptPair(ToneDeltaPair(secondaryContainer(), secondary(), 10.0, TonePolarity::NEARER, false));
            })
            .build();
    }

    virtual ColorPtr onSecondaryContainer() const
    {
        return Builder()
            .setName("on_secondary_container")
            .setPalette(secondaryP())
            .setTone([this](const DynamicScheme& s) {
                if (isMonochrome(s))
                    return s.isDark ? 90.0 : 10.0;
                if (!isFidelity(s))
                    return s.isDark ? 90.0 : 30.0;
                return DynamicColor::foregroundTone(secondaryContainer()->tone(s), 4.5);
            })
            .setBackground([this](const DynamicScheme&) { return secondaryContainer(); })
            .setContrastCurve(curve(3.0, 4.5, 7.0, 11.0))
            .build();
    }

    // ---- tertiary ----------------------------------------------------------------

    virtual ColorPtr tertiary() const
    {
        return Builder()
            .setName("tertiary")
            .setPalette(tertiaryP())
            .setTone([](const DynamicScheme& s) {
                if (isMonochrome(s))
                    return s.isDark ? 90.0 : 25.0;
                return s.isDark ? 80.0 : 40.0;
            })
            .setIsBackground(true)
            .setBackground(highestSurfaceFn())
            .setContrastCurve(curve(3.0, 4.5, 7.0, 7.0))
            .setToneDeltaPair([this](const DynamicScheme&) {
                return OptPair(ToneDeltaPair(tertiaryContainer(), tertiary(), 10.0, TonePolarity::NEARER, false));
            })
            .build();
    }

    virtual ColorPtr tertiaryDim() const { return nullptr; }

    virtual ColorPtr onTertiary() const
    {
        return Builder()
            .setName("on_tertiary")
            .setPalette(tertiaryP())
            .setTone([](const DynamicScheme& s) {
                if (isMonochrome(s))
                    return s.isDark ? 10.0 : 90.0;
                return s.isDark ? 20.0 : 100.0;
            })
            .setBackground([this](const DynamicScheme&) { return tertiary(); })
            .setContrastCurve(curve(4.5, 7.0, 11.0, 21.0))
            .build();
    }

    virtual ColorPtr tertiaryContainer() const
    {
        return Builder()
            .setName("tertiary_container")
            .setPalette(tertiaryP())
            .setTone([](const DynamicScheme& s) {
                if (isMonochrome(s))
                    return s.isDark ? 60.0 : 49.0;
                if (!isFidelity(s))
                    return s.isDark ? 30.0 : 90.0;
                const Hct proposedHct = s.tertiaryPalette->getHct(s.sourceColorHct.get_tone());
                return mcu::FixIfDisliked(proposedHct).get_tone();
            })
            .setIsBackground(true)
            .setBackground(highestSurfaceFn())
            .setContrastCurve(curve(1.0, 1.0, 3.0, 4.5))
            .setToneDeltaPair([this](const DynamicScheme&) {
                return OptPair(ToneDeltaPair(tertiaryContainer(), tertiary(), 10.0, TonePolarity::NEARER, false));
            })
            .build();
    }

    virtual ColorPtr onTertiaryContainer() const
    {
        return Builder()
            .setName("on_tertiary_container")
            .setPalette(tertiaryP())
            .setTone([this](const DynamicScheme& s) {
                if (isMonochrome(s))
                    return s.isDark ? 0.0 : 100.0;
                if (!isFidelity(s))
                    return s.isDark ? 90.0 : 30.0;
                return DynamicColor::foregroundTone(tertiaryContainer()->tone(s), 4.5);
            })
            .setBackground([this](const DynamicScheme&) { return tertiaryContainer(); })
            .setContrastCurve(curve(3.0, 4.5, 7.0, 11.0))
            .build();
    }

    // ---- error -------------------------------------------------------------------

    virtual ColorPtr error() const
    {
        return Builder()
            .setName("error")
            .setPalette(errorP())
            .setTone([](const DynamicScheme& s) { return s.isDark ? 80.0 : 40.0; })
            .setIsBackground(true)
            .setBackground(highestSurfaceFn())
            .setContrastCurve(curve(3.0, 4.5, 7.0, 7.0))
            .setToneDeltaPair([this](const DynamicScheme&) {
                return OptPair(ToneDeltaPair(errorContainer(), error(), 10.0, TonePolarity::NEARER, false));
            })
            .build();
    }

    virtual ColorPtr errorDim() const { return nullptr; }

    virtual ColorPtr onError() const
    {
        return Builder()
            .setName("on_error")
            .setPalette(errorP())
            .setTone([](const DynamicScheme& s) { return s.isDark ? 20.0 : 100.0; })
            .setBackground([this](const DynamicScheme&) { return error(); })
            .setContrastCurve(curve(4.5, 7.0, 11.0, 21.0))
            .build();
    }

    virtual ColorPtr errorContainer() const
    {
        return Builder()
            .setName("error_container")
            .setPalette(errorP())
            .setTone([](const DynamicScheme& s) { return s.isDark ? 30.0 : 90.0; })
            .setIsBackground(true)
            .setBackground(highestSurfaceFn())
            .setContrastCurve(curve(1.0, 1.0, 3.0, 4.5))
            .setToneDeltaPair([this](const DynamicScheme&) {
                return OptPair(ToneDeltaPair(errorContainer(), error(), 10.0, TonePolarity::NEARER, false));
            })
            .build();
    }

    virtual ColorPtr onErrorContainer() const
    {
        return Builder()
            .setName("on_error_container")
            .setPalette(errorP())
            .setTone([](const DynamicScheme& s) {
                if (isMonochrome(s))
                    return s.isDark ? 90.0 : 10.0;
                return s.isDark ? 90.0 : 30.0;
            })
            .setBackground([this](const DynamicScheme&) { return errorContainer(); })
            .setContrastCurve(curve(3.0, 4.5, 7.0, 11.0))
            .build();
    }

    // ---- primary fixed -----------------------------------------------------------

    virtual ColorPtr primaryFixed() const
    {
        return Builder()
            .setName("primary_fixed")
            .setPalette(primaryP())
            .setTone([](const DynamicScheme& s) { return isMonochrome(s) ? 40.0 : 90.0; })
            .setIsBackground(true)
            .setBackground(highestSurfaceFn())
            .setContrastCurve(curve(1.0, 1.0, 3.0, 4.5))
            .setToneDeltaPair([this](const DynamicScheme&) {
                return OptPair(ToneDeltaPair(primaryFixed(), primaryFixedDim(), 10.0, TonePolarity::LIGHTER, true));
            })
            .build();
    }

    virtual ColorPtr primaryFixedDim() const
    {
        return Builder()
            .setName("primary_fixed_dim")
            .setPalette(primaryP())
            .setTone([](const DynamicScheme& s) { return isMonochrome(s) ? 30.0 : 80.0; })
            .setIsBackground(true)
            .setBackground(highestSurfaceFn())
            .setContrastCurve(curve(1.0, 1.0, 3.0, 4.5))
            .setToneDeltaPair([this](const DynamicScheme&) {
                return OptPair(ToneDeltaPair(primaryFixed(), primaryFixedDim(), 10.0, TonePolarity::LIGHTER, true));
            })
            .build();
    }

    virtual ColorPtr onPrimaryFixed() const
    {
        return Builder()
            .setName("on_primary_fixed")
            .setPalette(primaryP())
            .setTone([](const DynamicScheme& s) { return isMonochrome(s) ? 100.0 : 10.0; })
            .setBackground([this](const DynamicScheme&) { return primaryFixedDim(); })
            .setSecondBackground([this](const DynamicScheme&) { return primaryFixed(); })
            .setContrastCurve(curve(4.5, 7.0, 11.0, 21.0))
            .build();
    }

    virtual ColorPtr onPrimaryFixedVariant() const
    {
        return Builder()
            .setName("on_primary_fixed_variant")
            .setPalette(primaryP())
            .setTone([](const DynamicScheme& s) { return isMonochrome(s) ? 90.0 : 30.0; })
            .setBackground([this](const DynamicScheme&) { return primaryFixedDim(); })
            .setSecondBackground([this](const DynamicScheme&) { return primaryFixed(); })
            .setContrastCurve(curve(3.0, 4.5, 7.0, 11.0))
            .build();
    }

    // ---- secondary fixed ---------------------------------------------------------

    virtual ColorPtr secondaryFixed() const
    {
        return Builder()
            .setName("secondary_fixed")
            .setPalette(secondaryP())
            .setTone([](const DynamicScheme& s) { return isMonochrome(s) ? 80.0 : 90.0; })
            .setIsBackground(true)
            .setBackground(highestSurfaceFn())
            .setContrastCurve(curve(1.0, 1.0, 3.0, 4.5))
            .setToneDeltaPair([this](const DynamicScheme&) {
                return OptPair(ToneDeltaPair(secondaryFixed(), secondaryFixedDim(), 10.0, TonePolarity::LIGHTER, true));
            })
            .build();
    }

    virtual ColorPtr secondaryFixedDim() const
    {
        return Builder()
            .setName("secondary_fixed_dim")
            .setPalette(secondaryP())
            .setTone([](const DynamicScheme& s) { return isMonochrome(s) ? 70.0 : 80.0; })
            .setIsBackground(true)
            .setBackground(highestSurfaceFn())
            .setContrastCurve(curve(1.0, 1.0, 3.0, 4.5))
            .setToneDeltaPair([this](const DynamicScheme&) {
                return OptPair(ToneDeltaPair(secondaryFixed(), secondaryFixedDim(), 10.0, TonePolarity::LIGHTER, true));
            })
            .build();
    }

    virtual ColorPtr onSecondaryFixed() const
    {
        return Builder()
            .setName("on_secondary_fixed")
            .setPalette(secondaryP())
            .setTone([](const DynamicScheme&) { return 10.0; })
            .setBackground([this](const DynamicScheme&) { return secondaryFixedDim(); })
            .setSecondBackground([this](const DynamicScheme&) { return secondaryFixed(); })
            .setContrastCurve(curve(4.5, 7.0, 11.0, 21.0))
            .build();
    }

    virtual ColorPtr onSecondaryFixedVariant() const
    {
        return Builder()
            .setName("on_secondary_fixed_variant")
            .setPalette(secondaryP())
            .setTone([](const DynamicScheme& s) { return isMonochrome(s) ? 25.0 : 30.0; })
            .setBackground([this](const DynamicScheme&) { return secondaryFixedDim(); })
            .setSecondBackground([this](const DynamicScheme&) { return secondaryFixed(); })
            .setContrastCurve(curve(3.0, 4.5, 7.0, 11.0))
            .build();
    }

    // ---- tertiary fixed ----------------------------------------------------------

    virtual ColorPtr tertiaryFixed() const
    {
        return Builder()
            .setName("tertiary_fixed")
            .setPalette(tertiaryP())
            .setTone([](const DynamicScheme& s) { return isMonochrome(s) ? 40.0 : 90.0; })
            .setIsBackground(true)
            .setBackground(highestSurfaceFn())
            .setContrastCurve(curve(1.0, 1.0, 3.0, 4.5))
            .setToneDeltaPair([this](const DynamicScheme&) {
                return OptPair(ToneDeltaPair(tertiaryFixed(), tertiaryFixedDim(), 10.0, TonePolarity::LIGHTER, true));
            })
            .build();
    }

    virtual ColorPtr tertiaryFixedDim() const
    {
        return Builder()
            .setName("tertiary_fixed_dim")
            .setPalette(tertiaryP())
            .setTone([](const DynamicScheme& s) { return isMonochrome(s) ? 30.0 : 80.0; })
            .setIsBackground(true)
            .setBackground(highestSurfaceFn())
            .setContrastCurve(curve(1.0, 1.0, 3.0, 4.5))
            .setToneDeltaPair([this](const DynamicScheme&) {
                return OptPair(ToneDeltaPair(tertiaryFixed(), tertiaryFixedDim(), 10.0, TonePolarity::LIGHTER, true));
            })
            .build();
    }

    virtual ColorPtr onTertiaryFixed() const
    {
        return Builder()
            .setName("on_tertiary_fixed")
            .setPalette(tertiaryP())
            .setTone([](const DynamicScheme& s) { return isMonochrome(s) ? 100.0 : 10.0; })
            .setBackground([this](const DynamicScheme&) { return tertiaryFixedDim(); })
            .setSecondBackground([this](const DynamicScheme&) { return tertiaryFixed(); })
            .setContrastCurve(curve(4.5, 7.0, 11.0, 21.0))
            .build();
    }

    virtual ColorPtr onTertiaryFixedVariant() const
    {
        return Builder()
            .setName("on_tertiary_fixed_variant")
            .setPalette(tertiaryP())
            .setTone([](const DynamicScheme& s) { return isMonochrome(s) ? 90.0 : 30.0; })
            .setBackground([this](const DynamicScheme&) { return tertiaryFixedDim(); })
            .setSecondBackground([this](const DynamicScheme&) { return tertiaryFixed(); })
            .setContrastCurve(curve(3.0, 4.5, 7.0, 11.0))
            .build();
    }

    // ---- Android-only roles ------------------------------------------------------

    virtual ColorPtr controlActivated() const
    {
        return Builder()
            .setName("control_activated")
            .setPalette(primaryP())
            .setTone([](const DynamicScheme& s) { return s.isDark ? 30.0 : 90.0; })
            .setIsBackground(true)
            .build();
    }

    virtual ColorPtr controlNormal() const
    {
        return Builder()
            .setName("control_normal")
            .setPalette(neutralVariant())
            .setTone([](const DynamicScheme& s) { return s.isDark ? 80.0 : 30.0; })
            .build();
    }

    virtual ColorPtr controlHighlight() const
    {
        return Builder()
            .setName("control_highlight")
            .setPalette(neutral())
            .setTone([](const DynamicScheme& s) { return s.isDark ? 100.0 : 0.0; })
            .setOpacity([](const DynamicScheme& s) { return OptDouble(s.isDark ? 0.20 : 0.12); })
            .build();
    }

    virtual ColorPtr textPrimaryInverse() const
    {
        return Builder()
            .setName("text_primary_inverse")
            .setPalette(neutral())
            .setTone([](const DynamicScheme& s) { return s.isDark ? 10.0 : 90.0; })
            .build();
    }

    virtual ColorPtr textSecondaryAndTertiaryInverse() const
    {
        return Builder()
            .setName("text_secondary_and_tertiary_inverse")
            .setPalette(neutralVariant())
            .setTone([](const DynamicScheme& s) { return s.isDark ? 30.0 : 80.0; })
            .build();
    }

    virtual ColorPtr textPrimaryInverseDisableOnly() const
    {
        return Builder()
            .setName("text_primary_inverse_disable_only")
            .setPalette(neutral())
            .setTone([](const DynamicScheme& s) { return s.isDark ? 10.0 : 90.0; })
            .build();
    }

    virtual ColorPtr textSecondaryAndTertiaryInverseDisabled() const
    {
        return Builder()
            .setName("text_secondary_and_tertiary_inverse_disabled")
            .setPalette(neutral())
            .setTone([](const DynamicScheme& s) { return s.isDark ? 10.0 : 90.0; })
            .build();
    }

    virtual ColorPtr textHintInverse() const
    {
        return Builder()
            .setName("text_hint_inverse")
            .setPalette(neutral())
            .setTone([](const DynamicScheme& s) { return s.isDark ? 10.0 : 90.0; })
            .build();
    }

    // ---- the rules ---------------------------------------------------------------

    virtual ColorPtr highestSurface(const DynamicScheme& s) const
    {
        return s.isDark ? surfaceBright() : surfaceDim();
    }

    virtual Hct getHct(const DynamicScheme& scheme, const DynamicColor& color) const
    {
        const double tone = getTone(scheme, color);
        return color.palette(scheme)->getHct(tone);
    }

    virtual double getTone(const DynamicScheme& scheme, const DynamicColor& color) const
    {
        const bool decreasingContrast = scheme.contrastLevel < 0;
        const OptPair toneDeltaPair = color.toneDeltaPair ? color.toneDeltaPair(scheme) : OptPair();

        // Case 1: dual foreground, pair of colors with delta constraint.
        if (toneDeltaPair)
        {
            const ColorPtr&    roleA        = toneDeltaPair->roleA;
            const ColorPtr&    roleB        = toneDeltaPair->roleB;
            const double       delta        = toneDeltaPair->delta;
            const TonePolarity polarity     = toneDeltaPair->polarity;
            const bool         stayTogether = toneDeltaPair->stayTogether;

            const bool aIsNearer = (polarity == TonePolarity::NEARER ||
                                    (polarity == TonePolarity::LIGHTER && !scheme.isDark) ||
                                    (polarity == TonePolarity::DARKER && !scheme.isDark));
            const ColorPtr& nearer  = aIsNearer ? roleA : roleB;
            const ColorPtr& farther = aIsNearer ? roleB : roleA;
            const bool   amNearer     = color.name == nearer->name;
            const double expansionDir = scheme.isDark ? 1 : -1;
            double nTone = nearer->tone(scheme);
            double fTone = farther->tone(scheme);

            // 1st round: solve to min for each, if background and contrast curve
            // are defined.
            if (color.background && nearer->contrastCurve && farther->contrastCurve)
            {
                const ColorPtr bg             = color.background(scheme);
                const OptCurve nContrastCurve = nearer->contrastCurve(scheme);
                const OptCurve fContrastCurve = farther->contrastCurve(scheme);
                if (bg && nContrastCurve && fContrastCurve)
                {
                    const double nContrast = nContrastCurve->get(scheme.contrastLevel);
                    const double fContrast = fContrastCurve->get(scheme.contrastLevel);
                    const double bgTone    = bg->getTone(scheme);

                    // If a color is good enough, it is not adjusted.
                    // Initial and adjusted tones for `nearer`
                    if (mcu::RatioOfTones(bgTone, nTone) < nContrast)
                        nTone = DynamicColor::foregroundTone(bgTone, nContrast);
                    // Initial and adjusted tones for `farther`
                    if (mcu::RatioOfTones(bgTone, fTone) < fContrast)
                        fTone = DynamicColor::foregroundTone(bgTone, fContrast);

                    if (decreasingContrast)
                    {
                        // If decreasing contrast, adjust color to the "bare minimum"
                        // that satisfies contrast.
                        nTone = DynamicColor::foregroundTone(bgTone, nContrast);
                        fTone = DynamicColor::foregroundTone(bgTone, fContrast);
                    }
                }
            }

            // If constraint is not satisfied, try another round.
            if ((fTone - nTone) * expansionDir < delta)
            {
                // 2nd round: expand farther to match delta.
                fTone = clampDouble(0, 100, nTone + delta * expansionDir);
                // If constraint is not satisfied, try another round.
                if ((fTone - nTone) * expansionDir < delta)
                    // 3rd round: contract nearer to match delta.
                    nTone = clampDouble(0, 100, fTone - delta * expansionDir);
            }

            // Avoids the 50-59 awkward zone.
            if (50 <= nTone && nTone < 60)
            {
                // If `nearer` is in the awkward zone, move it away, together with
                // `farther`.
                if (expansionDir > 0)
                {
                    nTone = 60;
                    fTone = std::max(fTone, nTone + delta * expansionDir);
                }
                else
                {
                    nTone = 49;
                    fTone = std::min(fTone, nTone + delta * expansionDir);
                }
            }
            else if (50 <= fTone && fTone < 60)
            {
                if (stayTogether)
                {
                    // Fixes both, to avoid two colors on opposite sides of the "awkward
                    // zone".
                    if (expansionDir > 0)
                    {
                        nTone = 60;
                        fTone = std::max(fTone, nTone + delta * expansionDir);
                    }
                    else
                    {
                        nTone = 49;
                        fTone = std::min(fTone, nTone + delta * expansionDir);
                    }
                }
                else
                {
                    // Not required to stay together; fixes just one.
                    if (expansionDir > 0)
                        fTone = 60;
                    else
                        fTone = 49;
                }
            }

            // Returns `nTone` if this color is `nearer`, otherwise `fTone`.
            return amNearer ? nTone : fTone;
        }

        // Case 2: No contrast pair; just solve for itself.
        double answer = color.tone(scheme);

        ColorPtr bgColor  = color.background ? color.background(scheme) : nullptr;
        OptCurve curveNow = color.contrastCurve ? color.contrastCurve(scheme) : OptCurve();
        if (!bgColor || !curveNow)
            return answer;   // No adjustment for colors with no background.

        const double bgTone       = bgColor->getTone(scheme);
        const double desiredRatio = curveNow->get(scheme.contrastLevel);

        if (mcu::RatioOfTones(bgTone, answer) >= desiredRatio)
        {
            // Don't "improve" what's good enough.
        }
        else
        {
            // Rough improvement.
            answer = DynamicColor::foregroundTone(bgTone, desiredRatio);
        }

        if (decreasingContrast)
            answer = DynamicColor::foregroundTone(bgTone, desiredRatio);

        if (color.isBackground && 50 <= answer && answer < 60)
        {
            // Must adjust
            if (mcu::RatioOfTones(49, bgTone) >= desiredRatio)
                answer = 49;
            else
                answer = 60;
        }

        ColorPtr second = color.secondBackground ? color.secondBackground(scheme) : nullptr;
        if (!second)
            return answer;

        // Case 3: Adjust for dual backgrounds.
        const double bgTone1 = bgColor->getTone(scheme);
        const double bgTone2 = second->getTone(scheme);
        const double upper   = std::max(bgTone1, bgTone2);
        const double lower   = std::min(bgTone1, bgTone2);

        if (mcu::RatioOfTones(upper, answer) >= desiredRatio &&
            mcu::RatioOfTones(lower, answer) >= desiredRatio)
            return answer;

        // The darkest light tone that satisfies the desired ratio,
        // or -1 if such ratio cannot be reached.
        const double lightOption = mcu::Lighter(upper, desiredRatio);
        // The lightest dark tone that satisfies the desired ratio,
        // or -1 if such ratio cannot be reached.
        const double darkOption = mcu::Darker(lower, desiredRatio);

        // Tones suitable for the foreground.
        std::vector<double> availables;
        if (lightOption != -1)
            availables.push_back(lightOption);
        if (darkOption != -1)
            availables.push_back(darkOption);

        const bool prefersLight = DynamicColor::tonePrefersLightForeground(bgTone1) ||
                                  DynamicColor::tonePrefersLightForeground(bgTone2);
        if (prefersLight)
            return (lightOption == -1) ? 100 : lightOption;
        if (availables.size() == 1)
            return availables[0];
        return (darkOption == -1) ? 0 : darkOption;
    }

    // ---- scheme palettes ---------------------------------------------------------

    virtual PalettePtr getPrimaryPalette(Variant variant, const Hct& sourceColorHct, bool isDark,
                                         Platform platform, double contrastLevel) const
    {
        (void)isDark; (void)platform; (void)contrastLevel;
        switch (variant)
        {
        case Variant::Content:
        case Variant::Fidelity:
            return TonalPalette::fromHueAndChroma(sourceColorHct.get_hue(), sourceColorHct.get_chroma());
        case Variant::FruitSalad:
            return TonalPalette::fromHueAndChroma(
                mcu::SanitizeDegreesDouble(sourceColorHct.get_hue() - 50.0), 48.0);
        case Variant::Monochrome:
            return TonalPalette::fromHueAndChroma(sourceColorHct.get_hue(), 0.0);
        case Variant::Neutral:
            return TonalPalette::fromHueAndChroma(sourceColorHct.get_hue(), 12.0);
        case Variant::Rainbow:
            return TonalPalette::fromHueAndChroma(sourceColorHct.get_hue(), 48.0);
        case Variant::TonalSpot:
            return TonalPalette::fromHueAndChroma(sourceColorHct.get_hue(), 36.0);
        case Variant::Expressive:
            return TonalPalette::fromHueAndChroma(
                mcu::SanitizeDegreesDouble(sourceColorHct.get_hue() + 240), 40);
        case Variant::Vibrant:
            return TonalPalette::fromHueAndChroma(sourceColorHct.get_hue(), 200.0);
        }
        return TonalPalette::fromHueAndChroma(sourceColorHct.get_hue(), 36.0);
    }

    virtual PalettePtr getSecondaryPalette(Variant variant, const Hct& sourceColorHct, bool isDark,
                                           Platform platform, double contrastLevel) const
    {
        (void)isDark; (void)platform; (void)contrastLevel;
        switch (variant)
        {
        case Variant::Content:
        case Variant::Fidelity:
            return TonalPalette::fromHueAndChroma(
                sourceColorHct.get_hue(),
                std::max(sourceColorHct.get_chroma() - 32.0, sourceColorHct.get_chroma() * 0.5));
        case Variant::FruitSalad:
            return TonalPalette::fromHueAndChroma(
                mcu::SanitizeDegreesDouble(sourceColorHct.get_hue() - 50.0), 36.0);
        case Variant::Monochrome:
            return TonalPalette::fromHueAndChroma(sourceColorHct.get_hue(), 0.0);
        case Variant::Neutral:
            return TonalPalette::fromHueAndChroma(sourceColorHct.get_hue(), 8.0);
        case Variant::Rainbow:
            return TonalPalette::fromHueAndChroma(sourceColorHct.get_hue(), 16.0);
        case Variant::TonalSpot:
            return TonalPalette::fromHueAndChroma(sourceColorHct.get_hue(), 16.0);
        case Variant::Expressive:
            return TonalPalette::fromHueAndChroma(
                DynamicScheme::getRotatedHue(sourceColorHct, { 0, 21, 51, 121, 151, 191, 271, 321, 360 },
                                             { 45, 95, 45, 20, 45, 90, 45, 45, 45 }),
                24.0);
        case Variant::Vibrant:
            return TonalPalette::fromHueAndChroma(
                DynamicScheme::getRotatedHue(sourceColorHct, { 0, 41, 61, 101, 131, 181, 251, 301, 360 },
                                             { 18, 15, 10, 12, 15, 18, 15, 12, 12 }),
                24.0);
        }
        return TonalPalette::fromHueAndChroma(sourceColorHct.get_hue(), 16.0);
    }

    virtual PalettePtr getTertiaryPalette(Variant variant, const Hct& sourceColorHct, bool isDark,
                                          Platform platform, double contrastLevel) const
    {
        (void)isDark; (void)platform; (void)contrastLevel;
        switch (variant)
        {
        case Variant::Content:
            return TonalPalette::fromHct(mcu::FixIfDisliked(
                mcu::TemperatureCache(sourceColorHct).GetAnalogousColors(/* count= */ 3, /* divisions= */ 6)[2]));
        case Variant::Fidelity:
            return TonalPalette::fromHct(
                mcu::FixIfDisliked(mcu::TemperatureCache(sourceColorHct).GetComplement()));
        case Variant::FruitSalad:
            return TonalPalette::fromHueAndChroma(sourceColorHct.get_hue(), 36.0);
        case Variant::Monochrome:
            return TonalPalette::fromHueAndChroma(sourceColorHct.get_hue(), 0.0);
        case Variant::Neutral:
            return TonalPalette::fromHueAndChroma(sourceColorHct.get_hue(), 16.0);
        case Variant::Rainbow:
        case Variant::TonalSpot:
            return TonalPalette::fromHueAndChroma(
                mcu::SanitizeDegreesDouble(sourceColorHct.get_hue() + 60.0), 24.0);
        case Variant::Expressive:
            return TonalPalette::fromHueAndChroma(
                DynamicScheme::getRotatedHue(sourceColorHct, { 0, 21, 51, 121, 151, 191, 271, 321, 360 },
                                             { 120, 120, 20, 45, 20, 15, 20, 120, 120 }),
                32.0);
        case Variant::Vibrant:
            return TonalPalette::fromHueAndChroma(
                DynamicScheme::getRotatedHue(sourceColorHct, { 0, 41, 61, 101, 131, 181, 251, 301, 360 },
                                             { 35, 30, 20, 25, 30, 35, 30, 25, 25 }),
                32.0);
        }
        return TonalPalette::fromHueAndChroma(sourceColorHct.get_hue(), 24.0);
    }

    virtual PalettePtr getNeutralPalette(Variant variant, const Hct& sourceColorHct, bool isDark,
                                         Platform platform, double contrastLevel) const
    {
        (void)isDark; (void)platform; (void)contrastLevel;
        switch (variant)
        {
        case Variant::Content:
        case Variant::Fidelity:
            return TonalPalette::fromHueAndChroma(sourceColorHct.get_hue(), sourceColorHct.get_chroma() / 8.0);
        case Variant::FruitSalad:
            return TonalPalette::fromHueAndChroma(sourceColorHct.get_hue(), 10.0);
        case Variant::Monochrome:
            return TonalPalette::fromHueAndChroma(sourceColorHct.get_hue(), 0.0);
        case Variant::Neutral:
            return TonalPalette::fromHueAndChroma(sourceColorHct.get_hue(), 2.0);
        case Variant::Rainbow:
            return TonalPalette::fromHueAndChroma(sourceColorHct.get_hue(), 0.0);
        case Variant::TonalSpot:
            return TonalPalette::fromHueAndChroma(sourceColorHct.get_hue(), 6.0);
        case Variant::Expressive:
            return TonalPalette::fromHueAndChroma(mcu::SanitizeDegreesDouble(sourceColorHct.get_hue() + 15), 8);
        case Variant::Vibrant:
            return TonalPalette::fromHueAndChroma(sourceColorHct.get_hue(), 10);
        }
        return TonalPalette::fromHueAndChroma(sourceColorHct.get_hue(), 6.0);
    }

    virtual PalettePtr getNeutralVariantPalette(Variant variant, const Hct& sourceColorHct, bool isDark,
                                                Platform platform, double contrastLevel) const
    {
        (void)isDark; (void)platform; (void)contrastLevel;
        switch (variant)
        {
        case Variant::Content:
        case Variant::Fidelity:
            return TonalPalette::fromHueAndChroma(sourceColorHct.get_hue(),
                                                  (sourceColorHct.get_chroma() / 8.0) + 4.0);
        case Variant::FruitSalad:
            return TonalPalette::fromHueAndChroma(sourceColorHct.get_hue(), 16.0);
        case Variant::Monochrome:
            return TonalPalette::fromHueAndChroma(sourceColorHct.get_hue(), 0.0);
        case Variant::Neutral:
            return TonalPalette::fromHueAndChroma(sourceColorHct.get_hue(), 2.0);
        case Variant::Rainbow:
            return TonalPalette::fromHueAndChroma(sourceColorHct.get_hue(), 0.0);
        case Variant::TonalSpot:
            return TonalPalette::fromHueAndChroma(sourceColorHct.get_hue(), 8.0);
        case Variant::Expressive:
            return TonalPalette::fromHueAndChroma(mcu::SanitizeDegreesDouble(sourceColorHct.get_hue() + 15), 12);
        case Variant::Vibrant:
            return TonalPalette::fromHueAndChroma(sourceColorHct.get_hue(), 12);
        }
        return TonalPalette::fromHueAndChroma(sourceColorHct.get_hue(), 8.0);
    }

    // Null: the default error palette (hue 25, chroma 84).
    virtual PalettePtr getErrorPalette(Variant, const Hct&, bool, Platform, double) const
    {
        return nullptr;
    }

protected:
    static bool isFidelity(const DynamicScheme& scheme)
    {
        return scheme.variant == Variant::Fidelity || scheme.variant == Variant::Content;
    }

    static bool isMonochrome(const DynamicScheme& scheme) { return scheme.variant == Variant::Monochrome; }

    static double findDesiredChromaByTone(double hue, double chroma, double tone, bool byDecreasingTone)
    {
        double answer = tone;

        Hct closestToChroma(hue, chroma, tone);
        if (closestToChroma.get_chroma() < chroma)
        {
            double chromaPeak = closestToChroma.get_chroma();
            while (closestToChroma.get_chroma() < chroma)
            {
                answer += byDecreasingTone ? -1.0 : 1.0;
                const Hct potentialSolution(hue, chroma, answer);
                if (chromaPeak > potentialSolution.get_chroma())
                    break;
                if (std::abs(potentialSolution.get_chroma() - chroma) < 0.4)
                    break;

                const double potentialDelta = std::abs(potentialSolution.get_chroma() - chroma);
                const double currentDelta   = std::abs(closestToChroma.get_chroma() - chroma);
                if (potentialDelta < currentDelta)
                    closestToChroma = potentialSolution;
                chromaPeak = std::max(chromaPeak, potentialSolution.get_chroma());
            }
        }
        return answer;
    }

    // (s) -> s.primaryPalette and friends.
    static Fn<const TonalPalette*> primaryP() { return [](const DynamicScheme& s) { return s.primaryPalette.get(); }; }
    static Fn<const TonalPalette*> secondaryP() { return [](const DynamicScheme& s) { return s.secondaryPalette.get(); }; }
    static Fn<const TonalPalette*> tertiaryP() { return [](const DynamicScheme& s) { return s.tertiaryPalette.get(); }; }
    static Fn<const TonalPalette*> neutral() { return [](const DynamicScheme& s) { return s.neutralPalette.get(); }; }
    static Fn<const TonalPalette*> neutralVariant() { return [](const DynamicScheme& s) { return s.neutralVariantPalette.get(); }; }
    static Fn<const TonalPalette*> errorP() { return [](const DynamicScheme& s) { return s.errorPalette.get(); }; }

    // this::highestSurface
    Fn<ColorPtr> highestSurfaceFn() const
    {
        return [this](const DynamicScheme& s) { return highestSurface(s); };
    }
};

//-----------------------------------------------------------------------------
// ColorSpec2025
//-----------------------------------------------------------------------------

class ColorSpec2025 : public ColorSpec2021
{
public:
    // ---- surfaces ----------------------------------------------------------------

    ColorPtr background() const override
    {
        // Remapped to surface for 2025 spec.
        ColorPtr color2025 = toBuilder(surface()).setName("background").build();
        return toBuilder(ColorSpec2021::background()).extendSpecVersion(Spec::Spec2025, color2025).build();
    }

    ColorPtr onBackground() const override
    {
        // Remapped to onSurface for 2025 spec.
        Builder color2025Builder = toBuilder(onSurface()).setName("on_background");
        color2025Builder.setTone([this](const DynamicScheme& s) {
            return s.platform == Platform::WATCH ? 100.0 : onSurface()->getTone(s);
        });
        return toBuilder(ColorSpec2021::onBackground())
            .extendSpecVersion(Spec::Spec2025, color2025Builder.build())
            .build();
    }

    ColorPtr surface() const override
    {
        ColorPtr color2025 =
            Builder()
                .setName("surface")
                .setPalette(neutral())
                .setTone([](const DynamicScheme& s) {
                    if (s.platform == Platform::PHONE)
                    {
                        if (s.isDark)
                            return 4.0;
                        if (isYellow(s.neutralPalette->getHue()))
                            return 99.0;
                        if (s.variant == Variant::Vibrant)
                            return 97.0;
                        return 98.0;
                    }
                    return 0.0;
                })
                .setIsBackground(true)
                .build();
        return toBuilder(ColorSpec2021::surface()).extendSpecVersion(Spec::Spec2025, color2025).build();
    }

    ColorPtr surfaceDim() const override
    {
        ColorPtr color2025 =
            Builder()
                .setName("surface_dim")
                .setPalette(neutral())
                .setTone([](const DynamicScheme& s) {
                    if (s.isDark)
                        return 4.0;
                    if (isYellow(s.neutralPalette->getHue()))
                        return 90.0;
                    if (s.variant == Variant::Vibrant)
                        return 85.0;
                    return 87.0;
                })
                .setIsBackground(true)
                .setChromaMultiplier([](const DynamicScheme& s) {
                    if (!s.isDark)
                    {
                        if (s.variant == Variant::Neutral)
                            return 2.5;
                        if (s.variant == Variant::TonalSpot)
                            return 1.7;
                        if (s.variant == Variant::Expressive)
                            return isYellow(s.neutralPalette->getHue()) ? 2.7 : 1.75;
                        if (s.variant == Variant::Vibrant)
                            return 1.36;
                    }
                    return 1.0;
                })
                .build();
        return toBuilder(ColorSpec2021::surfaceDim()).extendSpecVersion(Spec::Spec2025, color2025).build();
    }

    ColorPtr surfaceBright() const override
    {
        ColorPtr color2025 =
            Builder()
                .setName("surface_bright")
                .setPalette(neutral())
                .setTone([](const DynamicScheme& s) {
                    if (s.isDark)
                        return 18.0;
                    if (isYellow(s.neutralPalette->getHue()))
                        return 99.0;
                    if (s.variant == Variant::Vibrant)
                        return 97.0;
                    return 98.0;
                })
                .setIsBackground(true)
                .setChromaMultiplier([](const DynamicScheme& s) {
                    if (s.isDark)
                    {
                        if (s.variant == Variant::Neutral)
                            return 2.5;
                        if (s.variant == Variant::TonalSpot)
                            return 1.7;
                        if (s.variant == Variant::Expressive)
                            return isYellow(s.neutralPalette->getHue()) ? 2.7 : 1.75;
                        if (s.variant == Variant::Vibrant)
                            return 1.36;
                    }
                    return 1.0;
                })
                .build();
        return toBuilder(ColorSpec2021::surfaceBright()).extendSpecVersion(Spec::Spec2025, color2025).build();
    }

    ColorPtr surfaceContainerLowest() const override
    {
        ColorPtr color2025 = Builder()
                                 .setName("surface_container_lowest")
                                 .setPalette(neutral())
                                 .setTone([](const DynamicScheme& s) { return s.isDark ? 0.0 : 100.0; })
                                 .setIsBackground(true)
                                 .build();
        return toBuilder(ColorSpec2021::surfaceContainerLowest())
            .extendSpecVersion(Spec::Spec2025, color2025)
            .build();
    }

    ColorPtr surfaceContainerLow() const override
    {
        ColorPtr color2025 =
            Builder()
                .setName("surface_container_low")
                .setPalette(neutral())
                .setTone([](const DynamicScheme& s) {
                    if (s.platform == Platform::PHONE)
                    {
                        if (s.isDark)
                            return 6.0;
                        if (isYellow(s.neutralPalette->getHue()))
                            return 98.0;
                        if (s.variant == Variant::Vibrant)
                            return 95.0;
                        return 96.0;
                    }
                    return 15.0;
                })
                .setIsBackground(true)
                .setChromaMultiplier([](const DynamicScheme& s) {
                    if (s.platform == Platform::PHONE)
                    {
                        if (s.variant == Variant::Neutral)
                            return 1.3;
                        if (s.variant == Variant::TonalSpot)
                            return 1.25;
                        if (s.variant == Variant::Expressive)
                            return isYellow(s.neutralPalette->getHue()) ? 1.3 : 1.15;
                        if (s.variant == Variant::Vibrant)
                            return 1.08;
                    }
                    return 1.0;
                })
                .build();
        return toBuilder(ColorSpec2021::surfaceContainerLow())
            .extendSpecVersion(Spec::Spec2025, color2025)
            .build();
    }

    ColorPtr surfaceContainer() const override
    {
        ColorPtr color2025 =
            Builder()
                .setName("surface_container")
                .setPalette(neutral())
                .setTone([](const DynamicScheme& s) {
                    if (s.platform == Platform::PHONE)
                    {
                        if (s.isDark)
                            return 9.0;
                        if (isYellow(s.neutralPalette->getHue()))
                            return 96.0;
                        if (s.variant == Variant::Vibrant)
                            return 92.0;
                        return 94.0;
                    }
                    return 20.0;
                })
                .setIsBackground(true)
                .setChromaMultiplier([](const DynamicScheme& s) {
                    if (s.platform == Platform::PHONE)
                    {
                        if (s.variant == Variant::Neutral)
                            return 1.6;
                        if (s.variant == Variant::TonalSpot)
                            return 1.4;
                        if (s.variant == Variant::Expressive)
                            return isYellow(s.neutralPalette->getHue()) ? 1.6 : 1.3;
                        if (s.variant == Variant::Vibrant)
                            return 1.15;
                    }
                    return 1.0;
                })
                .build();
        return toBuilder(ColorSpec2021::surfaceContainer()).extendSpecVersion(Spec::Spec2025, color2025).build();
    }

    ColorPtr surfaceContainerHigh() const override
    {
        ColorPtr color2025 =
            Builder()
                .setName("surface_container_high")
                .setPalette(neutral())
                .setTone([](const DynamicScheme& s) {
                    if (s.platform == Platform::PHONE)
                    {
                        if (s.isDark)
                            return 12.0;
                        if (isYellow(s.neutralPalette->getHue()))
                            return 94.0;
                        if (s.variant == Variant::Vibrant)
                            return 90.0;
                        return 92.0;
                    }
                    return 25.0;
                })
                .setIsBackground(true)
                .setChromaMultiplier([](const DynamicScheme& s) {
                    if (s.platform == Platform::PHONE)
                    {
                        if (s.variant == Variant::Neutral)
                            return 1.9;
                        if (s.variant == Variant::TonalSpot)
                            return 1.5;
                        if (s.variant == Variant::Expressive)
                            return isYellow(s.neutralPalette->getHue()) ? 1.95 : 1.45;
                        if (s.variant == Variant::Vibrant)
                            return 1.22;
                    }
                    return 1.0;
                })
                .build();
        return toBuilder(ColorSpec2021::surfaceContainerHigh())
            .extendSpecVersion(Spec::Spec2025, color2025)
            .build();
    }

    ColorPtr surfaceContainerHighest() const override
    {
        ColorPtr color2025 =
            Builder()
                .setName("surface_container_highest")
                .setPalette(neutral())
                .setTone([](const DynamicScheme& s) {
                    if (s.isDark)
                        return 15.0;
                    if (isYellow(s.neutralPalette->getHue()))
                        return 92.0;
                    if (s.variant == Variant::Vibrant)
                        return 88.0;
                    return 90.0;
                })
                .setIsBackground(true)
                .setChromaMultiplier([](const DynamicScheme& s) {
                    if (s.variant == Variant::Neutral)
                        return 2.2;
                    if (s.variant == Variant::TonalSpot)
                        return 1.7;
                    if (s.variant == Variant::Expressive)
                        return isYellow(s.neutralPalette->getHue()) ? 2.3 : 1.6;
                    if (s.variant == Variant::Vibrant)
                        return 1.29;
                    return 1.0;
                })
                .build();
        return toBuilder(ColorSpec2021::surfaceContainerHighest())
            .extendSpecVersion(Spec::Spec2025, color2025)
            .build();
    }

    ColorPtr onSurface() const override
    {
        ColorPtr color2025 =
            Builder()
                .setName("on_surface")
                .setPalette(neutral())
                .setTone([this](const DynamicScheme& s) {
                    if (s.variant == Variant::Vibrant)
                        return tMaxC(*s.neutralPalette, 0, 100, 1.1);
                    // For all other variants, the initial tone should be the default
                    // tone, which is the same as the background color.
                    return DynamicColor::getInitialToneFromBackground(phoneSurfaceOrHigh())(s);
                })
                .setChromaMultiplier(neutralTextChroma())
                .setBackground(phoneSurfaceOrHigh())
                .setContrastCurve([](const DynamicScheme& s) {
                    return OptCurve(s.isDark && s.platform == Platform::PHONE ? getContrastCurve(11)
                                                                              : getContrastCurve(9));
                })
                .build();
        return toBuilder(ColorSpec2021::onSurface()).extendSpecVersion(Spec::Spec2025, color2025).build();
    }

    ColorPtr surfaceVariant() const override
    {
        // Remapped to surfaceContainerHighest for 2025 spec.
        ColorPtr color2025 = toBuilder(surfaceContainerHighest()).setName("surface_variant").build();
        return toBuilder(ColorSpec2021::surfaceVariant()).extendSpecVersion(Spec::Spec2025, color2025).build();
    }

    ColorPtr onSurfaceVariant() const override
    {
        ColorPtr color2025 =
            Builder()
                .setName("on_surface_variant")
                .setPalette(neutral())
                .setChromaMultiplier(neutralTextChroma())
                .setBackground(phoneSurfaceOrHigh())
                .setContrastCurve([](const DynamicScheme& s) {
                    return OptCurve(s.platform == Platform::PHONE
                                        ? (s.isDark ? getContrastCurve(6) : getContrastCurve(4.5))
                                        : getContrastCurve(7));
                })
                .build();
        return toBuilder(ColorSpec2021::onSurfaceVariant())
            .extendSpecVersion(Spec::Spec2025, color2025)
            .build();
    }

    ColorPtr inverseSurface() const override
    {
        ColorPtr color2025 = Builder()
                                 .setName("inverse_surface")
                                 .setPalette(neutral())
                                 .setTone([](const DynamicScheme& s) { return s.isDark ? 98.0 : 4.0; })
                                 .setIsBackground(true)
                                 .build();
        return toBuilder(ColorSpec2021::inverseSurface()).extendSpecVersion(Spec::Spec2025, color2025).build();
    }

    ColorPtr inverseOnSurface() const override
    {
        ColorPtr color2025 = Builder()
                                 .setName("inverse_on_surface")
                                 .setPalette(neutral())
                                 .setBackground([this](const DynamicScheme&) { return inverseSurface(); })
                                 .setContrastCurve([](const DynamicScheme&) { return OptCurve(getContrastCurve(7)); })
                                 .build();
        return toBuilder(ColorSpec2021::inverseOnSurface())
            .extendSpecVersion(Spec::Spec2025, color2025)
            .build();
    }

    ColorPtr outline() const override
    {
        ColorPtr color2025 =
            Builder()
                .setName("outline")
                .setPalette(neutral())
                .setChromaMultiplier(neutralTextChroma())
                .setBackground(phoneSurfaceOrHigh())
                .setContrastCurve([](const DynamicScheme& s) {
                    return OptCurve(s.platform == Platform::PHONE ? getContrastCurve(3) : getContrastCurve(4.5));
                })
                .build();
        return toBuilder(ColorSpec2021::outline()).extendSpecVersion(Spec::Spec2025, color2025).build();
    }

    ColorPtr outlineVariant() const override
    {
        ColorPtr color2025 =
            Builder()
                .setName("outline_variant")
                .setPalette(neutral())
                .setChromaMultiplier(neutralTextChroma())
                .setBackground(phoneSurfaceOrHigh())
                .setContrastCurve([](const DynamicScheme& s) {
                    return OptCurve(s.platform == Platform::PHONE ? getContrastCurve(1.5) : getContrastCurve(3));
                })
                .build();
        return toBuilder(ColorSpec2021::outlineVariant()).extendSpecVersion(Spec::Spec2025, color2025).build();
    }

    ColorPtr surfaceTint() const override
    {
        // Remapped to primary for 2025 spec.
        ColorPtr color2025 = toBuilder(primary()).setName("surface_tint").build();
        return toBuilder(ColorSpec2021::surfaceTint()).extendSpecVersion(Spec::Spec2025, color2025).build();
    }

    // ---- primary -----------------------------------------------------------------

    ColorPtr primary() const override
    {
        ColorPtr color2025 =
            Builder()
                .setName("primary")
                .setPalette(primaryP())
                .setTone([](const DynamicScheme& s) {
                    if (s.variant == Variant::Neutral)
                    {
                        if (s.platform == Platform::PHONE)
                            return s.isDark ? 80.0 : 40.0;
                        return 90.0;
                    }
                    if (s.variant == Variant::TonalSpot)
                    {
                        if (s.platform == Platform::PHONE)
                        {
                            if (s.isDark)
                                return 80.0;
                            return tMaxC(*s.primaryPalette);
                        }
                        return tMaxC(*s.primaryPalette, 0, 90);
                    }
                    if (s.variant == Variant::Expressive)
                    {
                        if (s.platform == Platform::PHONE)
                            return tMaxC(*s.primaryPalette, 0,
                                         s.isDark ? (isCyan(s.primaryPalette->getHue()) ? 88 : 98)
                                                  : (isYellow(s.primaryPalette->getHue()) ? 25 : 98));
                        return tMaxC(*s.primaryPalette);   // WATCH
                    }
                    // VIBRANT
                    if (s.platform == Platform::PHONE)
                        return tMaxC(*s.primaryPalette, 0, isCyan(s.primaryPalette->getHue()) ? 88 : 98);
                    return tMaxC(*s.primaryPalette);   // WATCH
                })
                .setIsBackground(true)
                .setBackground(phoneSurfaceOrHigh())
                .setContrastCurve([](const DynamicScheme& s) {
                    return OptCurve(s.platform == Platform::PHONE ? getContrastCurve(4.5) : getContrastCurve(7));
                })
                .setToneDeltaPair([this](const DynamicScheme& s) {
                    return s.platform == Platform::PHONE
                               ? OptPair(ToneDeltaPair(primaryContainer(), primary(), 5.0,
                                                       TonePolarity::RELATIVE_LIGHTER, DeltaConstraint::FARTHER))
                               : OptPair();
                })
                .build();
        return toBuilder(ColorSpec2021::primary()).extendSpecVersion(Spec::Spec2025, color2025).build();
    }

    ColorPtr primaryDim() const override
    {
        return Builder()
            .setName("primary_dim")
            .setPalette(primaryP())
            .setTone([](const DynamicScheme& s) {
                if (s.variant == Variant::Neutral)
                    return 85.0;
                if (s.variant == Variant::TonalSpot)
                    return tMaxC(*s.primaryPalette, 0, 90);
                return tMaxC(*s.primaryPalette);
            })
            .setIsBackground(true)
            .setBackground([this](const DynamicScheme&) { return surfaceContainerHigh(); })
            .setContrastCurve([](const DynamicScheme&) { return OptCurve(getContrastCurve(4.5)); })
            .setToneDeltaPair([this](const DynamicScheme&) {
                return OptPair(ToneDeltaPair(primaryDim(), primary(), 5.0, TonePolarity::DARKER,
                                             DeltaConstraint::FARTHER));
            })
            .build();
    }

    ColorPtr onPrimary() const override
    {
        ColorPtr color2025 =
            Builder()
                .setName("on_primary")
                .setPalette(primaryP())
                .setBackground([this](const DynamicScheme& s) {
                    return s.platform == Platform::PHONE ? primary() : primaryDim();
                })
                .setContrastCurve([](const DynamicScheme& s) {
                    return OptCurve(s.platform == Platform::PHONE ? getContrastCurve(6) : getContrastCurve(7));
                })
                .build();
        return toBuilder(ColorSpec2021::onPrimary()).extendSpecVersion(Spec::Spec2025, color2025).build();
    }

    ColorPtr primaryContainer() const override
    {
        ColorPtr color2025 =
            Builder()
                .setName("primary_container")
                .setPalette(primaryP())
                .setTone([](const DynamicScheme& s) {
                    if (s.platform == Platform::WATCH)
                        return 30.0;
                    if (s.variant == Variant::Neutral)
                        return s.isDark ? 30.0 : 90.0;
                    if (s.variant == Variant::TonalSpot)
                        return s.isDark ? tMinC(*s.primaryPalette, 35, 93) : tMaxC(*s.primaryPalette, 0, 90);
                    if (s.variant == Variant::Expressive)
                        return s.isDark ? tMinC(*s.primaryPalette, 30, 93)
                                        : tMaxC(*s.primaryPalette, 78, isCyan(s.primaryPalette->getHue()) ? 88 : 90);
                    // VIBRANT
                    return s.isDark ? tMinC(*s.primaryPalette, 66, 93)
                                    : tMaxC(*s.primaryPalette, 66, isCyan(s.primaryPalette->getHue()) ? 88 : 93);
                })
                .setIsBackground(true)
                .setBackground(phoneSurfaceOrNull())
                .setToneDeltaPair([this](const DynamicScheme& s) {
                    return s.platform == Platform::WATCH
                               ? OptPair(ToneDeltaPair(primaryContainer(), primaryDim(), 10.0,
                                                       TonePolarity::DARKER, DeltaConstraint::FARTHER))
                               : OptPair();
                })
                .setContrastCurve(containerCurve())
                .build();
        return toBuilder(ColorSpec2021::primaryContainer()).extendSpecVersion(Spec::Spec2025, color2025).build();
    }

    ColorPtr onPrimaryContainer() const override
    {
        ColorPtr color2025 = Builder()
                                 .setName("on_primary_container")
                                 .setPalette(primaryP())
                                 .setBackground([this](const DynamicScheme&) { return primaryContainer(); })
                                 .setContrastCurve(onCurve6or7())
                                 .build();
        return toBuilder(ColorSpec2021::onPrimaryContainer())
            .extendSpecVersion(Spec::Spec2025, color2025)
            .build();
    }

    ColorPtr inversePrimary() const override
    {
        ColorPtr color2025 = Builder()
                                 .setName("inverse_primary")
                                 .setPalette(primaryP())
                                 .setTone([](const DynamicScheme& s) { return tMaxC(*s.primaryPalette); })
                                 .setBackground([this](const DynamicScheme&) { return inverseSurface(); })
                                 .setContrastCurve(onCurve6or7())
                                 .build();
        return toBuilder(ColorSpec2021::inversePrimary()).extendSpecVersion(Spec::Spec2025, color2025).build();
    }

    // ---- secondary ---------------------------------------------------------------

    ColorPtr secondary() const override
    {
        ColorPtr color2025 =
            Builder()
                .setName("secondary")
                .setPalette(secondaryP())
                .setTone([](const DynamicScheme& s) {
                    if (s.platform == Platform::WATCH)
                        return s.variant == Variant::Neutral ? 90.0 : tMaxC(*s.secondaryPalette, 0, 90);
                    if (s.variant == Variant::Neutral)
                        return s.isDark ? tMinC(*s.secondaryPalette, 0, 98) : tMaxC(*s.secondaryPalette);
                    if (s.variant == Variant::Vibrant)
                        return tMaxC(*s.secondaryPalette, 0, s.isDark ? 90 : 98);
                    // EXPRESSIVE and TONAL_SPOT
                    return s.isDark ? 80.0 : tMaxC(*s.secondaryPalette);
                })
                .setIsBackground(true)
                .setBackground(phoneSurfaceOrHigh())
                .setContrastCurve([](const DynamicScheme& s) {
                    return OptCurve(s.platform == Platform::PHONE ? getContrastCurve(4.5) : getContrastCurve(7));
                })
                .setToneDeltaPair([this](const DynamicScheme& s) {
                    return s.platform == Platform::PHONE
                               ? OptPair(ToneDeltaPair(secondaryContainer(), secondary(), 5.0,
                                                       TonePolarity::RELATIVE_LIGHTER, DeltaConstraint::FARTHER))
                               : OptPair();
                })
                .build();
        return toBuilder(ColorSpec2021::secondary()).extendSpecVersion(Spec::Spec2025, color2025).build();
    }

    ColorPtr secondaryDim() const override
    {
        return Builder()
            .setName("secondary_dim")
            .setPalette(secondaryP())
            .setTone([](const DynamicScheme& s) {
                if (s.variant == Variant::Neutral)
                    return 85.0;
                return tMaxC(*s.secondaryPalette, 0, 90);
            })
            .setIsBackground(true)
            .setBackground([this](const DynamicScheme&) { return surfaceContainerHigh(); })
            .setContrastCurve([](const DynamicScheme&) { return OptCurve(getContrastCurve(4.5)); })
            .setToneDeltaPair([this](const DynamicScheme&) {
                return OptPair(ToneDeltaPair(secondaryDim(), secondary(), 5.0, TonePolarity::DARKER,
                                             DeltaConstraint::FARTHER));
            })
            .build();
    }

    ColorPtr onSecondary() const override
    {
        ColorPtr color2025 =
            Builder()
                .setName("on_secondary")
                .setPalette(secondaryP())
                .setBackground([this](const DynamicScheme& s) {
                    return s.platform == Platform::PHONE ? secondary() : secondaryDim();
                })
                .setContrastCurve(onCurve6or7())
                .build();
        return toBuilder(ColorSpec2021::onSecondary()).extendSpecVersion(Spec::Spec2025, color2025).build();
    }

    ColorPtr secondaryContainer() const override
    {
        ColorPtr color2025 =
            Builder()
                .setName("secondary_container")
                .setPalette(secondaryP())
                .setTone([](const DynamicScheme& s) {
                    if (s.platform == Platform::WATCH)
                        return 30.0;
                    if (s.variant == Variant::Vibrant)
                        return s.isDark ? tMinC(*s.secondaryPalette, 30, 40) : tMaxC(*s.secondaryPalette, 84, 90);
                    if (s.variant == Variant::Expressive)
                        return s.isDark ? 15.0 : tMaxC(*s.secondaryPalette, 90, 95);
                    return s.isDark ? 25.0 : 90.0;
                })
                .setIsBackground(true)
                .setBackground(phoneSurfaceOrNull())
                .setToneDeltaPair([this](const DynamicScheme& s) {
                    return s.platform == Platform::WATCH
                               ? OptPair(ToneDeltaPair(secondaryContainer(), secondaryDim(), 10.0,
                                                       TonePolarity::DARKER, DeltaConstraint::FARTHER))
                               : OptPair();
                })
                .setContrastCurve(containerCurve())
                .build();
        return toBuilder(ColorSpec2021::secondaryContainer())
            .extendSpecVersion(Spec::Spec2025, color2025)
            .build();
    }

    ColorPtr onSecondaryContainer() const override
    {
        ColorPtr color2025 = Builder()
                                 .setName("on_secondary_container")
                                 .setPalette(secondaryP())
                                 .setBackground([this](const DynamicScheme&) { return secondaryContainer(); })
                                 .setContrastCurve(onCurve6or7())
                                 .build();
        return toBuilder(ColorSpec2021::onSecondaryContainer())
            .extendSpecVersion(Spec::Spec2025, color2025)
            .build();
    }

    // ---- tertiary ----------------------------------------------------------------

    ColorPtr tertiary() const override
    {
        ColorPtr color2025 =
            Builder()
                .setName("tertiary")
                .setPalette(tertiaryP())
                .setTone([](const DynamicScheme& s) {
                    if (s.platform == Platform::WATCH)
                        return s.variant == Variant::TonalSpot ? tMaxC(*s.tertiaryPalette, 0, 90)
                                                               : tMaxC(*s.tertiaryPalette);
                    if (s.variant == Variant::Expressive || s.variant == Variant::Vibrant)
                        return tMaxC(*s.tertiaryPalette, /* lowerBound= */ 0,
                                     /* upperBound= */ isCyan(s.tertiaryPalette->getHue()) ? 88
                                                                                          : (s.isDark ? 98 : 100));
                    // NEUTRAL and TONAL_SPOT
                    return s.isDark ? tMaxC(*s.tertiaryPalette, 0, 98) : tMaxC(*s.tertiaryPalette);
                })
                .setIsBackground(true)
                .setBackground(phoneSurfaceOrHigh())
                .setContrastCurve([](const DynamicScheme& s) {
                    return OptCurve(s.platform == Platform::PHONE ? getContrastCurve(4.5) : getContrastCurve(7));
                })
                .setToneDeltaPair([this](const DynamicScheme& s) {
                    return s.platform == Platform::PHONE
                               ? OptPair(ToneDeltaPair(tertiaryContainer(), tertiary(), 5.0,
                                                       TonePolarity::RELATIVE_LIGHTER, DeltaConstraint::FARTHER))
                               : OptPair();
                })
                .build();
        return toBuilder(ColorSpec2021::tertiary()).extendSpecVersion(Spec::Spec2025, color2025).build();
    }

    ColorPtr tertiaryDim() const override
    {
        return Builder()
            .setName("tertiary_dim")
            .setPalette(tertiaryP())
            .setTone([](const DynamicScheme& s) {
                if (s.variant == Variant::TonalSpot)
                    return tMaxC(*s.tertiaryPalette, 0, 90);
                return tMaxC(*s.tertiaryPalette);
            })
            .setIsBackground(true)
            .setBackground([this](const DynamicScheme&) { return surfaceContainerHigh(); })
            .setContrastCurve([](const DynamicScheme&) { return OptCurve(getContrastCurve(4.5)); })
            .setToneDeltaPair([this](const DynamicScheme&) {
                return OptPair(ToneDeltaPair(tertiaryDim(), tertiary(), 5.0, TonePolarity::DARKER,
                                             DeltaConstraint::FARTHER));
            })
            .build();
    }

    ColorPtr onTertiary() const override
    {
        ColorPtr color2025 =
            Builder()
                .setName("on_tertiary")
                .setPalette(tertiaryP())
                .setBackground([this](const DynamicScheme& s) {
                    return s.platform == Platform::PHONE ? tertiary() : tertiaryDim();
                })
                .setContrastCurve(onCurve6or7())
                .build();
        return toBuilder(ColorSpec2021::onTertiary()).extendSpecVersion(Spec::Spec2025, color2025).build();
    }

    ColorPtr tertiaryContainer() const override
    {
        ColorPtr color2025 =
            Builder()
                .setName("tertiary_container")
                .setPalette(tertiaryP())
                .setTone([](const DynamicScheme& s) {
                    if (s.platform == Platform::WATCH)
                        return s.variant == Variant::TonalSpot ? tMaxC(*s.tertiaryPalette, 0, 90)
                                                               : tMaxC(*s.tertiaryPalette);
                    if (s.variant == Variant::Neutral)
                        return s.isDark ? tMaxC(*s.tertiaryPalette, 0, 93) : tMaxC(*s.tertiaryPalette, 0, 96);
                    if (s.variant == Variant::TonalSpot)
                        return tMaxC(*s.tertiaryPalette, 0, s.isDark ? 93 : 100);
                    if (s.variant == Variant::Expressive)
                        return tMaxC(*s.tertiaryPalette, /* lowerBound= */ 75,
                                     /* upperBound= */ isCyan(s.tertiaryPalette->getHue()) ? 88
                                                                                          : (s.isDark ? 93 : 100));
                    // VIBRANT
                    return s.isDark ? tMaxC(*s.tertiaryPalette, 0, 93) : tMaxC(*s.tertiaryPalette, 72, 100);
                })
                .setIsBackground(true)
                .setBackground(phoneSurfaceOrNull())
                .setToneDeltaPair([this](const DynamicScheme& s) {
                    return s.platform == Platform::WATCH
                               ? OptPair(ToneDeltaPair(tertiaryContainer(), tertiaryDim(), 10.0,
                                                       TonePolarity::DARKER, DeltaConstraint::FARTHER))
                               : OptPair();
                })
                .setContrastCurve(containerCurve())
                .build();
        return toBuilder(ColorSpec2021::tertiaryContainer())
            .extendSpecVersion(Spec::Spec2025, color2025)
            .build();
    }

    ColorPtr onTertiaryContainer() const override
    {
        ColorPtr color2025 = Builder()
                                 .setName("on_tertiary_container")
                                 .setPalette(tertiaryP())
                                 .setBackground([this](const DynamicScheme&) { return tertiaryContainer(); })
                                 .setContrastCurve(onCurve6or7())
                                 .build();
        return toBuilder(ColorSpec2021::onTertiaryContainer())
            .extendSpecVersion(Spec::Spec2025, color2025)
            .build();
    }

    // ---- error -------------------------------------------------------------------

    ColorPtr error() const override
    {
        ColorPtr color2025 =
            Builder()
                .setName("error")
                .setPalette(errorP())
                .setTone([](const DynamicScheme& s) {
                    if (s.platform == Platform::PHONE)
                        return s.isDark ? tMinC(*s.errorPalette, 0, 98) : tMaxC(*s.errorPalette);
                    return tMinC(*s.errorPalette);
                })
                .setIsBackground(true)
                .setBackground(phoneSurfaceOrHigh())
                .setContrastCurve([](const DynamicScheme& s) {
                    return OptCurve(s.platform == Platform::PHONE ? getContrastCurve(4.5) : getContrastCurve(7));
                })
                .setToneDeltaPair([this](const DynamicScheme& s) {
                    return s.platform == Platform::PHONE
                               ? OptPair(ToneDeltaPair(errorContainer(), error(), 5.0,
                                                       TonePolarity::RELATIVE_LIGHTER, DeltaConstraint::FARTHER))
                               : OptPair();
                })
                .build();
        return toBuilder(ColorSpec2021::error()).extendSpecVersion(Spec::Spec2025, color2025).build();
    }

    ColorPtr errorDim() const override
    {
        return Builder()
            .setName("error_dim")
            .setPalette(errorP())
            .setTone([](const DynamicScheme& s) { return tMinC(*s.errorPalette); })
            .setIsBackground(true)
            .setBackground([this](const DynamicScheme&) { return surfaceContainerHigh(); })
            .setContrastCurve([](const DynamicScheme&) { return OptCurve(getContrastCurve(4.5)); })
            .setToneDeltaPair([this](const DynamicScheme&) {
                return OptPair(ToneDeltaPair(errorDim(), error(), 5.0, TonePolarity::DARKER,
                                             DeltaConstraint::FARTHER));
            })
            .build();
    }

    ColorPtr onError() const override
    {
        ColorPtr color2025 =
            Builder()
                .setName("on_error")
                .setPalette(errorP())
                .setBackground([this](const DynamicScheme& s) {
                    return s.platform == Platform::PHONE ? error() : errorDim();
                })
                .setContrastCurve(onCurve6or7())
                .build();
        return toBuilder(ColorSpec2021::onError()).extendSpecVersion(Spec::Spec2025, color2025).build();
    }

    ColorPtr errorContainer() const override
    {
        ColorPtr color2025 =
            Builder()
                .setName("error_container")
                .setPalette(errorP())
                .setTone([](const DynamicScheme& s) {
                    if (s.platform == Platform::WATCH)
                        return 30.0;
                    return s.isDark ? tMinC(*s.errorPalette, 30, 93) : tMaxC(*s.errorPalette, 0, 90);
                })
                .setIsBackground(true)
                .setBackground(phoneSurfaceOrNull())
                .setToneDeltaPair([this](const DynamicScheme& s) {
                    return s.platform == Platform::WATCH
                               ? OptPair(ToneDeltaPair(errorContainer(), errorDim(), 10.0, TonePolarity::DARKER,
                                                       DeltaConstraint::FARTHER))
                               : OptPair();
                })
                .setContrastCurve(containerCurve())
                .build();
        return toBuilder(ColorSpec2021::errorContainer()).extendSpecVersion(Spec::Spec2025, color2025).build();
    }

    ColorPtr onErrorContainer() const override
    {
        ColorPtr color2025 =
            Builder()
                .setName("on_error_container")
                .setPalette(errorP())
                .setBackground([this](const DynamicScheme&) { return errorContainer(); })
                .setContrastCurve([](const DynamicScheme& s) {
                    return OptCurve(s.platform == Platform::PHONE ? getContrastCurve(4.5) : getContrastCurve(7));
                })
                .build();
        return toBuilder(ColorSpec2021::onErrorContainer())
            .extendSpecVersion(Spec::Spec2025, color2025)
            .build();
    }

    // ---- fixed -------------------------------------------------------------------

    ColorPtr primaryFixed() const override
    {
        ColorPtr color2025 = Builder()
                                 .setName("primary_fixed")
                                 .setPalette(primaryP())
                                 .setTone([this](const DynamicScheme& s) {
                                     const DynamicScheme tempS =
                                         DynamicScheme::from(s, /* isDark= */ false, /* contrastLevel= */ 0.0);
                                     return primaryContainer()->getTone(tempS);
                                 })
                                 .setIsBackground(true)
                                 .setBackground(phoneSurfaceOrNull())
                                 .setContrastCurve(containerCurve())
                                 .build();
        return toBuilder(ColorSpec2021::primaryFixed()).extendSpecVersion(Spec::Spec2025, color2025).build();
    }

    ColorPtr primaryFixedDim() const override
    {
        ColorPtr color2025 =
            Builder()
                .setName("primary_fixed_dim")
                .setPalette(primaryP())
                .setTone([this](const DynamicScheme& s) { return primaryFixed()->getTone(s); })
                .setIsBackground(true)
                .setToneDeltaPair([this](const DynamicScheme&) {
                    return OptPair(ToneDeltaPair(primaryFixedDim(), primaryFixed(), 5.0, TonePolarity::DARKER,
                                                 DeltaConstraint::EXACT));
                })
                .build();
        return toBuilder(ColorSpec2021::primaryFixedDim()).extendSpecVersion(Spec::Spec2025, color2025).build();
    }

    ColorPtr onPrimaryFixed() const override
    {
        ColorPtr color2025 = Builder()
                                 .setName("on_primary_fixed")
                                 .setPalette(primaryP())
                                 .setBackground([this](const DynamicScheme&) { return primaryFixedDim(); })
                                 .setContrastCurve([](const DynamicScheme&) { return OptCurve(getContrastCurve(7)); })
                                 .build();
        return toBuilder(ColorSpec2021::onPrimaryFixed()).extendSpecVersion(Spec::Spec2025, color2025).build();
    }

    ColorPtr onPrimaryFixedVariant() const override
    {
        ColorPtr color2025 = Builder()
                                 .setName("on_primary_fixed_variant")
                                 .setPalette(primaryP())
                                 .setBackground([this](const DynamicScheme&) { return primaryFixedDim(); })
                                 .setContrastCurve([](const DynamicScheme&) { return OptCurve(getContrastCurve(4.5)); })
                                 .build();
        return toBuilder(ColorSpec2021::onPrimaryFixedVariant())
            .extendSpecVersion(Spec::Spec2025, color2025)
            .build();
    }

    ColorPtr secondaryFixed() const override
    {
        ColorPtr color2025 = Builder()
                                 .setName("secondary_fixed")
                                 .setPalette(secondaryP())
                                 .setTone([this](const DynamicScheme& s) {
                                     const DynamicScheme tempS =
                                         DynamicScheme::from(s, /* isDark= */ false, /* contrastLevel= */ 0.0);
                                     return secondaryContainer()->getTone(tempS);
                                 })
                                 .setIsBackground(true)
                                 .setBackground(phoneSurfaceOrNull())
                                 .setContrastCurve(containerCurve())
                                 .build();
        return toBuilder(ColorSpec2021::secondaryFixed()).extendSpecVersion(Spec::Spec2025, color2025).build();
    }

    ColorPtr secondaryFixedDim() const override
    {
        ColorPtr color2025 =
            Builder()
                .setName("secondary_fixed_dim")
                .setPalette(secondaryP())
                .setTone([this](const DynamicScheme& s) { return secondaryFixed()->getTone(s); })
                .setIsBackground(true)
                .setToneDeltaPair([this](const DynamicScheme&) {
                    return OptPair(ToneDeltaPair(secondaryFixedDim(), secondaryFixed(), 5.0, TonePolarity::DARKER,
                                                 DeltaConstraint::EXACT));
                })
                .build();
        return toBuilder(ColorSpec2021::secondaryFixedDim())
            .extendSpecVersion(Spec::Spec2025, color2025)
            .build();
    }

    ColorPtr onSecondaryFixed() const override
    {
        ColorPtr color2025 = Builder()
                                 .setName("on_secondary_fixed")
                                 .setPalette(secondaryP())
                                 .setBackground([this](const DynamicScheme&) { return secondaryFixedDim(); })
                                 .setContrastCurve([](const DynamicScheme&) { return OptCurve(getContrastCurve(7)); })
                                 .build();
        return toBuilder(ColorSpec2021::onSecondaryFixed()).extendSpecVersion(Spec::Spec2025, color2025).build();
    }

    ColorPtr onSecondaryFixedVariant() const override
    {
        ColorPtr color2025 = Builder()
                                 .setName("on_secondary_fixed_variant")
                                 .setPalette(secondaryP())
                                 .setBackground([this](const DynamicScheme&) { return secondaryFixedDim(); })
                                 .setContrastCurve([](const DynamicScheme&) { return OptCurve(getContrastCurve(4.5)); })
                                 .build();
        return toBuilder(ColorSpec2021::onSecondaryFixedVariant())
            .extendSpecVersion(Spec::Spec2025, color2025)
            .build();
    }

    ColorPtr tertiaryFixed() const override
    {
        ColorPtr color2025 = Builder()
                                 .setName("tertiary_fixed")
                                 .setPalette(tertiaryP())
                                 .setTone([this](const DynamicScheme& s) {
                                     const DynamicScheme tempS =
                                         DynamicScheme::from(s, /* isDark= */ false, /* contrastLevel= */ 0.0);
                                     return tertiaryContainer()->getTone(tempS);
                                 })
                                 .setIsBackground(true)
                                 .setBackground(phoneSurfaceOrNull())
                                 .setContrastCurve(containerCurve())
                                 .build();
        return toBuilder(ColorSpec2021::tertiaryFixed()).extendSpecVersion(Spec::Spec2025, color2025).build();
    }

    ColorPtr tertiaryFixedDim() const override
    {
        ColorPtr color2025 =
            Builder()
                .setName("tertiary_fixed_dim")
                .setPalette(tertiaryP())
                .setTone([this](const DynamicScheme& s) { return tertiaryFixed()->getTone(s); })
                .setIsBackground(true)
                .setToneDeltaPair([this](const DynamicScheme&) {
                    return OptPair(ToneDeltaPair(tertiaryFixedDim(), tertiaryFixed(), 5.0, TonePolarity::DARKER,
                                                 DeltaConstraint::EXACT));
                })
                .build();
        return toBuilder(ColorSpec2021::tertiaryFixedDim()).extendSpecVersion(Spec::Spec2025, color2025).build();
    }

    ColorPtr onTertiaryFixed() const override
    {
        ColorPtr color2025 = Builder()
                                 .setName("on_tertiary_fixed")
                                 .setPalette(tertiaryP())
                                 .setBackground([this](const DynamicScheme&) { return tertiaryFixedDim(); })
                                 .setContrastCurve([](const DynamicScheme&) { return OptCurve(getContrastCurve(7)); })
                                 .build();
        return toBuilder(ColorSpec2021::onTertiaryFixed()).extendSpecVersion(Spec::Spec2025, color2025).build();
    }

    ColorPtr onTertiaryFixedVariant() const override
    {
        ColorPtr color2025 = Builder()
                                 .setName("on_tertiary_fixed_variant")
                                 .setPalette(tertiaryP())
                                 .setBackground([this](const DynamicScheme&) { return tertiaryFixedDim(); })
                                 .setContrastCurve([](const DynamicScheme&) { return OptCurve(getContrastCurve(4.5)); })
                                 .build();
        return toBuilder(ColorSpec2021::onTertiaryFixedVariant())
            .extendSpecVersion(Spec::Spec2025, color2025)
            .build();
    }

    // ---- Android-only roles ------------------------------------------------------

    ColorPtr controlActivated() const override
    {
        // Remapped to primaryContainer for 2025 spec.
        ColorPtr color2025 = toBuilder(primaryContainer()).setName("control_activated").build();
        return toBuilder(ColorSpec2021::controlActivated()).extendSpecVersion(Spec::Spec2025, color2025).build();
    }

    ColorPtr controlNormal() const override
    {
        // Remapped to onSurfaceVariant for 2025 spec.
        ColorPtr color2025 = toBuilder(onSurfaceVariant()).setName("control_normal").build();
        return toBuilder(ColorSpec2021::controlNormal()).extendSpecVersion(Spec::Spec2025, color2025).build();
    }

    ColorPtr textPrimaryInverse() const override
    {
        // Remapped to inverseOnSurface for 2025 spec.
        ColorPtr color2025 = toBuilder(inverseOnSurface()).setName("text_primary_inverse").build();
        return toBuilder(ColorSpec2021::textPrimaryInverse())
            .extendSpecVersion(Spec::Spec2025, color2025)
            .build();
    }

    // ---- the rules ---------------------------------------------------------------

    Hct getHct(const DynamicScheme& scheme, const DynamicColor& color) const override
    {
        // This is crucial for aesthetics: we aren't simply the taking the standard
        // color from the palette, we're taking the color at the tone that was
        // computed for it.
        const TonalPalette* palette = color.palette(scheme);
        const double tone = getTone(scheme, color);
        const double chromaMultiplier = color.chromaMultiplier ? color.chromaMultiplier(scheme) : 1.0;
        if (chromaMultiplier == 1.0)
            return palette->getHct(tone);
        const double chroma = palette->getChroma() * chromaMultiplier;
        if (tone == 99.0 && isYellow(palette->getHue()))
            return TonalPalette::fromHueAndChroma(palette->getHue(), chroma)->getHct(tone);
        return Hct(palette->getHue(), chroma, tone);
    }

    double getTone(const DynamicScheme& scheme, const DynamicColor& color) const override
    {
        const OptPair toneDeltaPair = color.toneDeltaPair ? color.toneDeltaPair(scheme) : OptPair();

        // Case 0: tone delta constraint.
        if (toneDeltaPair)
        {
            const ColorPtr&       roleA      = toneDeltaPair->roleA;
            const ColorPtr&       roleB      = toneDeltaPair->roleB;
            const TonePolarity    polarity   = toneDeltaPair->polarity;
            const DeltaConstraint constraint = toneDeltaPair->constraint;
            const double absoluteDelta =
                polarity == TonePolarity::DARKER ||
                        (polarity == TonePolarity::RELATIVE_LIGHTER && scheme.isDark) ||
                        (polarity == TonePolarity::RELATIVE_DARKER && !scheme.isDark)
                    ? -toneDeltaPair->delta
                    : toneDeltaPair->delta;

            const bool      amRoleA       = color.name == roleA->name;
            const ColorPtr& selfRole      = amRoleA ? roleA : roleB;
            const ColorPtr& referenceRole = amRoleA ? roleB : roleA;
            double       selfTone      = selfRole->tone(scheme);
            const double referenceTone = referenceRole->getTone(scheme);
            const double relativeDelta = absoluteDelta * (amRoleA ? 1 : -1);

            switch (constraint)
            {
            case DeltaConstraint::EXACT:
                selfTone = clampDouble(0, 100, referenceTone + relativeDelta);
                break;
            case DeltaConstraint::NEARER:
                if (relativeDelta > 0)
                    selfTone = clampDouble(0, 100, clampDouble(referenceTone, referenceTone + relativeDelta, selfTone));
                else
                    selfTone = clampDouble(0, 100, clampDouble(referenceTone + relativeDelta, referenceTone, selfTone));
                break;
            case DeltaConstraint::FARTHER:
                if (relativeDelta > 0)
                    selfTone = clampDouble(referenceTone + relativeDelta, 100, selfTone);
                else
                    selfTone = clampDouble(0, referenceTone + relativeDelta, selfTone);
                break;
            }

            if (color.background && color.contrastCurve)
            {
                const ColorPtr background    = color.background(scheme);
                const OptCurve contrastCurve = color.contrastCurve(scheme);
                if (background && contrastCurve)
                {
                    const double bgTone       = background->getTone(scheme);
                    const double selfContrast = contrastCurve->get(scheme.contrastLevel);
                    selfTone = mcu::RatioOfTones(bgTone, selfTone) >= selfContrast && scheme.contrastLevel >= 0
                                   ? selfTone
                                   : DynamicColor::foregroundTone(bgTone, selfContrast);
                }
            }

            // This can avoid the awkward tones for background colors including the
            // access fixed colors. Accent fixed dim colors should not be adjusted.
            if (color.isBackground && !endsWith(color.name, "_fixed_dim"))
            {
                if (selfTone >= 57)
                    selfTone = clampDouble(65, 100, selfTone);
                else
                    selfTone = clampDouble(0, 49, selfTone);
            }

            return selfTone;
        }

        // Case 1: No tone delta pair; just solve for itself.
        double answer = color.tone(scheme);

        ColorPtr bgColor  = color.background ? color.background(scheme) : nullptr;
        OptCurve curveNow = color.contrastCurve ? color.contrastCurve(scheme) : OptCurve();
        if (!bgColor || !curveNow)
            return answer;   // No adjustment for colors with no background.

        const double bgTone       = bgColor->getTone(scheme);
        const double desiredRatio = curveNow->get(scheme.contrastLevel);

        // Recalculate the tone from desired contrast ratio if the current
        // contrast ratio is not enough or desired contrast level is decreasing
        // (<0).
        answer = mcu::RatioOfTones(bgTone, answer) >= desiredRatio && scheme.contrastLevel >= 0
                     ? answer
                     : DynamicColor::foregroundTone(bgTone, desiredRatio);

        // This can avoid the awkward tones for background colors including the
        // access fixed colors. Accent fixed dim colors should not be adjusted.
        if (color.isBackground && !endsWith(color.name, "_fixed_dim"))
        {
            if (answer >= 57)
                answer = clampDouble(65, 100, answer);
            else
                answer = clampDouble(0, 49, answer);
        }

        ColorPtr second = color.secondBackground ? color.secondBackground(scheme) : nullptr;
        if (!second)
            return answer;

        // Case 2: Adjust for dual backgrounds.
        const double bgTone1 = bgColor->getTone(scheme);
        const double bgTone2 = second->getTone(scheme);
        const double upper   = std::max(bgTone1, bgTone2);
        const double lower   = std::min(bgTone1, bgTone2);

        if (mcu::RatioOfTones(upper, answer) >= desiredRatio &&
            mcu::RatioOfTones(lower, answer) >= desiredRatio)
            return answer;

        // The darkest light tone that satisfies the desired ratio,
        // or -1 if such ratio cannot be reached.
        const double lightOption = mcu::Lighter(upper, desiredRatio);
        // The lightest dark tone that satisfies the desired ratio,
        // or -1 if such ratio cannot be reached.
        const double darkOption = mcu::Darker(lower, desiredRatio);

        // Tones suitable for the foreground.
        std::vector<double> availables;
        if (lightOption != -1)
            availables.push_back(lightOption);
        if (darkOption != -1)
            availables.push_back(darkOption);

        const bool prefersLight = DynamicColor::tonePrefersLightForeground(bgTone1) ||
                                  DynamicColor::tonePrefersLightForeground(bgTone2);
        if (prefersLight)
            return (lightOption < 0) ? 100 : lightOption;
        if (availables.size() == 1)
            return availables[0];
        return (darkOption < 0) ? 0 : darkOption;
    }

    // ---- scheme palettes ---------------------------------------------------------

    PalettePtr getPrimaryPalette(Variant variant, const Hct& sourceColorHct, bool isDark, Platform platform,
                                 double contrastLevel) const override
    {
        const bool phone = platform == Platform::PHONE;
        switch (variant)
        {
        case Variant::Neutral:
            return TonalPalette::fromHueAndChroma(
                sourceColorHct.get_hue(),
                phone ? (isBlue(sourceColorHct.get_hue()) ? 12 : 8) : (isBlue(sourceColorHct.get_hue()) ? 16 : 12));
        case Variant::TonalSpot:
            return TonalPalette::fromHueAndChroma(sourceColorHct.get_hue(), phone && isDark ? 26 : 32);
        case Variant::Expressive:
            return TonalPalette::fromHueAndChroma(sourceColorHct.get_hue(), phone ? (isDark ? 36 : 48) : 40);
        case Variant::Vibrant:
            return TonalPalette::fromHueAndChroma(sourceColorHct.get_hue(), phone ? 74 : 56);
        default:
            return ColorSpec2021::getPrimaryPalette(variant, sourceColorHct, isDark, platform, contrastLevel);
        }
    }

    PalettePtr getSecondaryPalette(Variant variant, const Hct& sourceColorHct, bool isDark, Platform platform,
                                   double contrastLevel) const override
    {
        const bool phone = platform == Platform::PHONE;
        switch (variant)
        {
        case Variant::Neutral:
            return TonalPalette::fromHueAndChroma(
                sourceColorHct.get_hue(),
                phone ? (isBlue(sourceColorHct.get_hue()) ? 6 : 4) : (isBlue(sourceColorHct.get_hue()) ? 10 : 6));
        case Variant::TonalSpot:
            return TonalPalette::fromHueAndChroma(sourceColorHct.get_hue(), 16);
        case Variant::Expressive:
            return TonalPalette::fromHueAndChroma(
                DynamicScheme::getRotatedHue(sourceColorHct, { 0, 105, 140, 204, 253, 278, 300, 333, 360 },
                                             { -160, 155, -100, 96, -96, -156, -165, -160 }),
                phone ? (isDark ? 16 : 24) : 24);
        case Variant::Vibrant:
            return TonalPalette::fromHueAndChroma(
                DynamicScheme::getRotatedHue(sourceColorHct, { 0, 38, 105, 140, 333, 360 },
                                             { -14, 10, -14, 10, -14 }),
                phone ? 56 : 36);
        default:
            return ColorSpec2021::getSecondaryPalette(variant, sourceColorHct, isDark, platform, contrastLevel);
        }
    }

    PalettePtr getTertiaryPalette(Variant variant, const Hct& sourceColorHct, bool isDark, Platform platform,
                                  double contrastLevel) const override
    {
        const bool phone = platform == Platform::PHONE;
        switch (variant)
        {
        case Variant::Neutral:
            return TonalPalette::fromHueAndChroma(
                DynamicScheme::getRotatedHue(sourceColorHct, { 0, 38, 105, 161, 204, 278, 333, 360 },
                                             { -32, 26, 10, -39, 24, -15, -32 }),
                phone ? 20 : 36);
        case Variant::TonalSpot:
            return TonalPalette::fromHueAndChroma(
                DynamicScheme::getRotatedHue(sourceColorHct, { 0, 20, 71, 161, 333, 360 },
                                             { -40, 48, -32, 40, -32 }),
                phone ? 28 : 32);
        case Variant::Expressive:
            return TonalPalette::fromHueAndChroma(
                DynamicScheme::getRotatedHue(sourceColorHct, { 0, 105, 140, 204, 253, 278, 300, 333, 360 },
                                             { -165, 160, -105, 101, -101, -160, -170, -165 }),
                48);
        case Variant::Vibrant:
            return TonalPalette::fromHueAndChroma(
                DynamicScheme::getRotatedHue(sourceColorHct, { 0, 38, 71, 105, 140, 161, 253, 333, 360 },
                                             { -72, 35, 24, -24, 62, 50, 62, -72 }),
                56);
        default:
            return ColorSpec2021::getTertiaryPalette(variant, sourceColorHct, isDark, platform, contrastLevel);
        }
    }

    PalettePtr getNeutralPalette(Variant variant, const Hct& sourceColorHct, bool isDark, Platform platform,
                                 double contrastLevel) const override
    {
        const bool phone = platform == Platform::PHONE;
        switch (variant)
        {
        case Variant::Neutral:
            return TonalPalette::fromHueAndChroma(sourceColorHct.get_hue(), phone ? 1.4 : 6);
        case Variant::TonalSpot:
            return TonalPalette::fromHueAndChroma(sourceColorHct.get_hue(), phone ? 5 : 10);
        case Variant::Expressive:
            return TonalPalette::fromHueAndChroma(getExpressiveNeutralHue(sourceColorHct),
                                                  getExpressiveNeutralChroma(sourceColorHct, isDark, platform));
        case Variant::Vibrant:
            return TonalPalette::fromHueAndChroma(getVibrantNeutralHue(sourceColorHct),
                                                  getVibrantNeutralChroma(sourceColorHct, platform));
        default:
            return ColorSpec2021::getNeutralPalette(variant, sourceColorHct, isDark, platform, contrastLevel);
        }
    }

    PalettePtr getNeutralVariantPalette(Variant variant, const Hct& sourceColorHct, bool isDark,
                                        Platform platform, double contrastLevel) const override
    {
        const bool phone = platform == Platform::PHONE;
        switch (variant)
        {
        case Variant::Neutral:
            return TonalPalette::fromHueAndChroma(sourceColorHct.get_hue(), (phone ? 1.4 : 6) * 2.2);
        case Variant::TonalSpot:
            return TonalPalette::fromHueAndChroma(sourceColorHct.get_hue(), (phone ? 5 : 10) * 1.7);
        case Variant::Expressive:
        {
            const double expressiveNeutralHue    = getExpressiveNeutralHue(sourceColorHct);
            const double expressiveNeutralChroma = getExpressiveNeutralChroma(sourceColorHct, isDark, platform);
            return TonalPalette::fromHueAndChroma(
                expressiveNeutralHue,
                expressiveNeutralChroma *
                    (expressiveNeutralHue >= 105 && expressiveNeutralHue < 125 ? 1.6 : 2.3));
        }
        case Variant::Vibrant:
        {
            const double vibrantNeutralHue    = getVibrantNeutralHue(sourceColorHct);
            const double vibrantNeutralChroma = getVibrantNeutralChroma(sourceColorHct, platform);
            return TonalPalette::fromHueAndChroma(vibrantNeutralHue, vibrantNeutralChroma * 1.29);
        }
        default:
            return ColorSpec2021::getNeutralVariantPalette(variant, sourceColorHct, isDark, platform, contrastLevel);
        }
    }

    PalettePtr getErrorPalette(Variant variant, const Hct& sourceColorHct, bool isDark, Platform platform,
                               double contrastLevel) const override
    {
        const bool   phone    = platform == Platform::PHONE;
        const double errorHue = DynamicScheme::getPiecewiseValue(
            sourceColorHct, { 0, 3, 13, 23, 33, 43, 153, 273, 360 }, { 12, 22, 32, 12, 22, 32, 22, 12 });
        switch (variant)
        {
        case Variant::Neutral:
            return TonalPalette::fromHueAndChroma(errorHue, phone ? 50 : 40);
        case Variant::TonalSpot:
            return TonalPalette::fromHueAndChroma(errorHue, phone ? 60 : 48);
        case Variant::Expressive:
            return TonalPalette::fromHueAndChroma(errorHue, phone ? 64 : 48);
        case Variant::Vibrant:
            return TonalPalette::fromHueAndChroma(errorHue, phone ? 80 : 60);
        default:
            return ColorSpec2021::getErrorPalette(variant, sourceColorHct, isDark, platform, contrastLevel);
        }
    }

private:
    static bool endsWith(const std::string& s, const char* tail)
    {
        const size_t n = std::char_traits<char>::length(tail);
        return s.size() >= n && s.compare(s.size() - n, n, tail) == 0;
    }

    static double findBestToneForChroma(double hue, double chroma, double tone, bool byDecreasingTone)
    {
        double answer = tone;
        Hct    bestCandidate(hue, chroma, answer);
        while (bestCandidate.get_chroma() < chroma)
        {
            if (tone < 0 || tone > 100)
                break;
            tone += byDecreasingTone ? -1.0 : 1.0;
            const Hct newCandidate(hue, chroma, tone);
            if (bestCandidate.get_chroma() < newCandidate.get_chroma())
            {
                bestCandidate = newCandidate;
                answer        = tone;
            }
        }
        return answer;
    }

    static double tMaxC(const TonalPalette& palette, double lowerBound = 0, double upperBound = 100,
                        double chromaMultiplier = 1)
    {
        const double answer =
            findBestToneForChroma(palette.getHue(), palette.getChroma() * chromaMultiplier, 100, true);
        return clampDouble(lowerBound, upperBound, answer);
    }

    static double tMinC(const TonalPalette& palette, double lowerBound = 0, double upperBound = 100)
    {
        const double answer = findBestToneForChroma(palette.getHue(), palette.getChroma(), 0, false);
        return clampDouble(lowerBound, upperBound, answer);
    }

    static ContrastCurve getContrastCurve(double defaultContrast)
    {
        if (defaultContrast == 1.5)
            return { 1.5, 1.5, 3, 5.5 };
        if (defaultContrast == 3)
            return { 3, 3, 4.5, 7 };
        if (defaultContrast == 4.5)
            return { 4.5, 4.5, 7, 11 };
        if (defaultContrast == 6)
            return { 6, 6, 7, 11 };
        if (defaultContrast == 7)
            return { 7, 7, 11, 21 };
        if (defaultContrast == 9)
            return { 9, 9, 11, 21 };
        if (defaultContrast == 11)
            return { 11, 11, 21, 21 };
        if (defaultContrast == 21)
            return { 21, 21, 21, 21 };
        return { defaultContrast, defaultContrast, 7, 21 };
    }

    static double getExpressiveNeutralHue(const Hct& sourceColorHct)
    {
        return DynamicScheme::getRotatedHue(sourceColorHct, { 0, 71, 124, 253, 278, 300, 360 },
                                            { 10, 0, 10, 0, 10, 0 });
    }

    static double getExpressiveNeutralChroma(const Hct& sourceColorHct, bool isDark, Platform platform)
    {
        const double neutralHue = getExpressiveNeutralHue(sourceColorHct);
        return platform == Platform::PHONE ? (isDark ? (isYellow(neutralHue) ? 6 : 14) : 18) : 12;
    }

    static double getVibrantNeutralHue(const Hct& sourceColorHct)
    {
        return DynamicScheme::getRotatedHue(sourceColorHct, { 0, 38, 105, 140, 333, 360 },
                                            { -14, 10, -14, 10, -14 });
    }

    static double getVibrantNeutralChroma(const Hct& sourceColorHct, Platform platform)
    {
        const double neutralHue = getVibrantNeutralHue(sourceColorHct);
        return platform == Platform::PHONE ? 28 : (isBlue(neutralHue) ? 28 : 20);
    }

    // The lambdas the 2025 roles repeat.

    // (s) -> PHONE ? (isDark ? surfaceBright() : surfaceDim()) : surfaceContainerHigh()
    Fn<ColorPtr> phoneSurfaceOrHigh() const
    {
        return [this](const DynamicScheme& s) {
            if (s.platform == Platform::PHONE)
                return s.isDark ? surfaceBright() : surfaceDim();
            return surfaceContainerHigh();
        };
    }

    // (s) -> PHONE ? (isDark ? surfaceBright() : surfaceDim()) : null
    Fn<ColorPtr> phoneSurfaceOrNull() const
    {
        return [this](const DynamicScheme& s) -> ColorPtr {
            if (s.platform == Platform::PHONE)
                return s.isDark ? surfaceBright() : surfaceDim();
            return nullptr;
        };
    }

    // The chroma multiplier of on_surface, on_surface_variant, outline and
    // outline_variant.
    static Fn<double> neutralTextChroma()
    {
        return [](const DynamicScheme& s) {
            if (s.platform == Platform::PHONE)
            {
                if (s.variant == Variant::Neutral)
                    return 2.2;
                if (s.variant == Variant::TonalSpot)
                    return 1.7;
                if (s.variant == Variant::Expressive)
                    return isYellow(s.neutralPalette->getHue()) ? (s.isDark ? 3.0 : 2.3) : 1.6;
            }
            return 1.0;
        };
    }

    // (s) -> PHONE && contrastLevel > 0 ? getContrastCurve(1.5) : null
    static Fn<OptCurve> containerCurve()
    {
        return [](const DynamicScheme& s) {
            return s.platform == Platform::PHONE && s.contrastLevel > 0 ? OptCurve(getContrastCurve(1.5))
                                                                        : OptCurve();
        };
    }

    // (s) -> PHONE ? getContrastCurve(6) : getContrastCurve(7)
    static Fn<OptCurve> onCurve6or7()
    {
        return [](const DynamicScheme& s) {
            return OptCurve(s.platform == Platform::PHONE ? getContrastCurve(6) : getContrastCurve(7));
        };
    }
};

//-----------------------------------------------------------------------------
// ColorSpecs, and DynamicColor's methods that go through them
//-----------------------------------------------------------------------------

const ColorSpec2021& spec2021()
{
    static const ColorSpec2021 s;
    return s;
}

const ColorSpec2025& spec2025()
{
    static const ColorSpec2025 s;
    return s;
}

// ColorSpecs.get(specVersion).
const ColorSpec2021& colorSpec(Spec v) { return v == Spec::Spec2025 ? spec2025() : spec2021(); }

uint32_t DynamicColor::getArgb(const DynamicScheme& scheme) const
{
    const uint32_t argb = getHct(scheme).ToInt();
    const OptDouble o   = opacity ? opacity(scheme) : OptDouble();
    if (!o)
        return argb;
    int alpha = (int)javaRound(*o * 255);
    alpha     = alpha < 0 ? 0 : alpha > 255 ? 255 : alpha;
    return (argb & 0x00ffffffu) | ((uint32_t)alpha << 24);
}

Hct DynamicColor::getHct(const DynamicScheme& scheme) const
{
    return colorSpec(scheme.specVersion).getHct(scheme, *this);
}

double DynamicColor::getTone(const DynamicScheme& scheme) const
{
    return colorSpec(scheme.specVersion).getTone(scheme, *this);
}

//-----------------------------------------------------------------------------
// Roles, in DIL_COLOR_ROLES' order, off the newest spec (MaterialDynamicColors)
//-----------------------------------------------------------------------------

using RoleFn = ColorPtr (ColorSpec2021::*)() const;

const RoleFn kRoleFns[kRoleCount] = {
    &ColorSpec2021::primaryPaletteKeyColor,
    &ColorSpec2021::secondaryPaletteKeyColor,
    &ColorSpec2021::tertiaryPaletteKeyColor,
    &ColorSpec2021::neutralPaletteKeyColor,
    &ColorSpec2021::neutralVariantPaletteKeyColor,
    &ColorSpec2021::errorPaletteKeyColor,
    &ColorSpec2021::background,
    &ColorSpec2021::onBackground,
    &ColorSpec2021::surface,
    &ColorSpec2021::surfaceDim,
    &ColorSpec2021::surfaceBright,
    &ColorSpec2021::surfaceContainerLowest,
    &ColorSpec2021::surfaceContainerLow,
    &ColorSpec2021::surfaceContainer,
    &ColorSpec2021::surfaceContainerHigh,
    &ColorSpec2021::surfaceContainerHighest,
    &ColorSpec2021::onSurface,
    &ColorSpec2021::surfaceVariant,
    &ColorSpec2021::onSurfaceVariant,
    &ColorSpec2021::inverseSurface,
    &ColorSpec2021::inverseOnSurface,
    &ColorSpec2021::outline,
    &ColorSpec2021::outlineVariant,
    &ColorSpec2021::shadow,
    &ColorSpec2021::scrim,
    &ColorSpec2021::surfaceTint,
    &ColorSpec2021::primary,
    &ColorSpec2021::primaryDim,
    &ColorSpec2021::onPrimary,
    &ColorSpec2021::primaryContainer,
    &ColorSpec2021::onPrimaryContainer,
    &ColorSpec2021::inversePrimary,
    &ColorSpec2021::secondary,
    &ColorSpec2021::secondaryDim,
    &ColorSpec2021::onSecondary,
    &ColorSpec2021::secondaryContainer,
    &ColorSpec2021::onSecondaryContainer,
    &ColorSpec2021::tertiary,
    &ColorSpec2021::tertiaryDim,
    &ColorSpec2021::onTertiary,
    &ColorSpec2021::tertiaryContainer,
    &ColorSpec2021::onTertiaryContainer,
    &ColorSpec2021::error,
    &ColorSpec2021::errorDim,
    &ColorSpec2021::onError,
    &ColorSpec2021::errorContainer,
    &ColorSpec2021::onErrorContainer,
    &ColorSpec2021::primaryFixed,
    &ColorSpec2021::primaryFixedDim,
    &ColorSpec2021::onPrimaryFixed,
    &ColorSpec2021::onPrimaryFixedVariant,
    &ColorSpec2021::secondaryFixed,
    &ColorSpec2021::secondaryFixedDim,
    &ColorSpec2021::onSecondaryFixed,
    &ColorSpec2021::onSecondaryFixedVariant,
    &ColorSpec2021::tertiaryFixed,
    &ColorSpec2021::tertiaryFixedDim,
    &ColorSpec2021::onTertiaryFixed,
    &ColorSpec2021::onTertiaryFixedVariant,
    &ColorSpec2021::controlActivated,
    &ColorSpec2021::controlNormal,
    &ColorSpec2021::controlHighlight,
    &ColorSpec2021::textPrimaryInverse,
    &ColorSpec2021::textSecondaryAndTertiaryInverse,
    &ColorSpec2021::textPrimaryInverseDisableOnly,
    &ColorSpec2021::textSecondaryAndTertiaryInverseDisabled,
    &ColorSpec2021::textHintInverse,
};

Scheme roles_of(const DynamicScheme& scheme)
{
    const ColorSpec2021& colors = spec2025();   // MaterialDynamicColors' colorSpec
    Scheme out{};
    for (int i = 0; i < kRoleCount; ++i)
    {
        const ColorPtr c = (colors.*kRoleFns[i])();
        out.argb[i] = c ? c->getArgb(scheme) : 0u;
    }
    return out;
}

double clamp_contrast(double c)
{
    if (!(c >= -1.0))   // NaN too
        return c != c ? 0.0 : -1.0;
    return c > 1.0 ? 1.0 : c;
}

Variant clamp_variant(int v)
{
    return v >= 0 && v <= (int)Variant::FruitSalad ? (Variant)v : Variant::TonalSpot;
}

Spec to_spec(int s) { return s >= 2025 ? Spec::Spec2025 : Spec::Spec2021; }

// The Scheme* constructors: the palettes from the requested spec, the rules
// from the one it falls back to.
DynamicScheme make_dynamic(const Hct& source, Variant variant, bool dark, double contrast, Spec spec)
{
    const ColorSpec2021& cs = colorSpec(spec);
    const Platform       p  = Platform::PHONE;
    return DynamicScheme(source, variant, dark, contrast, p, spec,
                         cs.getPrimaryPalette(variant, source, dark, p, contrast),
                         cs.getSecondaryPalette(variant, source, dark, p, contrast),
                         cs.getTertiaryPalette(variant, source, dark, p, contrast),
                         cs.getNeutralPalette(variant, source, dark, p, contrast),
                         cs.getNeutralVariantPalette(variant, source, dark, p, contrast),
                         cs.getErrorPalette(variant, source, dark, p, contrast));
}

} // namespace

//-----------------------------------------------------------------------------
// The public side
//-----------------------------------------------------------------------------

Scheme make_scheme(uint32_t seed_argb, Variant variant, bool dark, double contrast, Spec spec)
{
    const Hct source(seed_argb | 0xFF000000u);
    return roles_of(make_dynamic(source, variant, dark, clamp_contrast(contrast), spec));
}

const char* role_name(Role r)
{
    static const char* const kNames[kRoleCount] = {
#define DIL_COLOR_ROLE_NAME_(n) #n,
        DIL_COLOR_ROLES(DIL_COLOR_ROLE_NAME_)
#undef DIL_COLOR_ROLE_NAME_
    };
    const int i = (int)r;
    return i >= 0 && i < kRoleCount ? kNames[i] : "";
}

int role_index(const char* name)
{
    if (!name)
        return -1;
    for (int i = 0; i < kRoleCount; ++i)
        if (std::strcmp(role_name((Role)i), name) == 0)
            return i;
    return -1;
}

int variant_index(const char* name)
{
    // Lower case, underscores and spaces dropped: "tonalSpot", "TONAL_SPOT".
    std::string key;
    for (const char* p = name ? name : ""; *p; ++p)
        if (*p != '_' && *p != ' ' && *p != '-')
            key += (char)dil::ascii::lower((unsigned char)*p);
    static const char* const kNames[] = { "tonalspot", "neutral",    "vibrant", "expressive", "fidelity",
                                          "content",   "monochrome", "rainbow", "fruitsalad" };
    for (int i = 0; i < (int)(sizeof kNames / sizeof kNames[0]); ++i)
        if (key == kNames[i])
            return i;
    return (int)Variant::TonalSpot;
}

Scheme scheme_from_palettes(const uint32_t palettes[5][13], bool dark, double contrast, Spec spec)
{
    // Step 6 of Android's 13 is "500", tone 50: the tone at which a palette's
    // hue carries the most of its chroma, so the one its hue and chroma are
    // read back from most faithfully.
    const auto palette_of = [&](int i) {
        const Hct mid(palettes[i][6] | 0xFF000000u);
        return TonalPalette::fromHueAndChroma(mid.get_hue(), mid.get_chroma());
    };
    const Hct source(palettes[0][6] | 0xFF000000u);
    const DynamicScheme s(source, Variant::TonalSpot, dark, clamp_contrast(contrast), Platform::PHONE, spec,
                          palette_of(0), palette_of(1), palette_of(2), palette_of(3), palette_of(4), nullptr);
    return roles_of(s);
}

uint32_t theme_role(int role, uint32_t seed, int variant, double contrast, bool dark, int spec,
                    bool use_system)
{
    if (role < 0 || role >= kRoleCount)
        return 0;

    const screen::DynamicColors& sys = screen::dynamic_colors();
    const bool system = use_system && sys.serial != 0;

    // One scheme, kept: a Theme reads every role with the same inputs.
    struct Key
    {
        uint32_t seed;
        int      variant;
        double   contrast;
        bool     dark;
        int      spec;
        uint32_t system_serial;   // 0: the seed's
        bool operator==(const Key& o) const
        {
            return seed == o.seed && variant == o.variant && contrast == o.contrast && dark == o.dark &&
                   spec == o.spec && system_serial == o.system_serial;
        }
    };
    // A few schemes, kept: two Themes with other inputs (a light page and a
    // dark sheet, two seeds) read in turn would otherwise make a whole scheme
    // again for every role. The contrast is keyed clamped, so a NaN is one key.
    struct Entry
    {
        Key      key;
        Scheme   scheme;
        uint64_t used = 0;   // 0: empty
    };
    static Entry    cache[4];
    static uint64_t clock = 0;

    const Key key{ seed, variant, clamp_contrast(contrast), dark, spec, system ? sys.serial : 0u };
    Entry* hit = nullptr;
    for (Entry& e : cache)
        if (e.used != 0 && e.key == key)
            hit = &e;
    if (!hit)
    {
        // The least lately used (an empty one first) makes room.
        hit = &cache[0];
        for (Entry& e : cache)
            if (e.used < hit->used)
                hit = &e;
        Scheme& made = hit->scheme;
        if (system)
        {
            // What the phone laid on its palettes, then whatever roles it named
            // itself on top (Android 14 on: every role it has a resource for).
            made = scheme_from_palettes(sys.palettes, dark, contrast, to_spec(spec));
            const uint32_t* named = dark ? sys.dark : sys.light;
            for (int i = 0; i < kRoleCount; ++i)
                if (named[i] != 0)
                    made.argb[i] = named[i];
        }
        else
            made = make_scheme(from_dil(seed), clamp_variant(variant), dark, contrast, to_spec(spec));
        hit->key = key;
    }
    hit->used = ++clock;
    return to_dil(hit->scheme.argb[role]);
}

} // namespace color
} // namespace dil
