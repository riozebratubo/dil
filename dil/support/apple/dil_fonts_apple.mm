// System fonts on the Mac and iOS (shared, in dil/support/apple): CoreText says which font is a family at a weight and
// which font has a code point, and dil::font loads it -- the sibling of dil_fonts_linux.cpp (fontconfig).
//
// A Mac font is often one face of a collection (Helvetica.ttc, PingFang.ttc) or a variable font (SF, SFNS.ttf),
// and dil::font reads the first face of a file. So the face CoreText picked is handed over as a font of its own:
// its tables, copied out of CoreText (CGFontCopyTableForTag) and laid out as a plain sfnt in memory. A variable
// font comes over at its default instance (SF: Regular), which is what decision 14 allows; its other weights
// are that face, thickened and slanted by dil::font (resolve_mac_face()). Apple Color Emoji is an `sbix` bitmap font stb_truetype
// cannot draw (Q11): it is never handed over, so emoji fall back to whatever outline font has them.

#include "dil/support/dil_desktop.h"
#include "dil/support/macos/dil_desktop_cocoa.h"

#include "dil/render/dil_font.h"
#include "dil/runtime/dil_log.h"

#import <CoreText/CoreText.h>
#import <Foundation/Foundation.h>

#include <string.h>
#include <strings.h>

#include <algorithm>

#include <string>
#include <vector>

namespace dil {
namespace desktop {

namespace {

void put16(std::vector<uint8_t>& v, uint32_t x) { v.push_back((uint8_t)(x >> 8)); v.push_back((uint8_t)x); }
void put32(std::vector<uint8_t>& v, uint32_t x)
{
    v.push_back((uint8_t)(x >> 24)); v.push_back((uint8_t)(x >> 16)); v.push_back((uint8_t)(x >> 8)); v.push_back((uint8_t)x);
}

std::string ps_name(CTFontRef f)
{
    CFStringRef n = CTFontCopyPostScriptName(f);
    if (!n)
        return std::string();
    char buf[256] = {};
    CFStringGetCString(n, buf, sizeof buf, kCFStringEncodingUTF8);
    CFRelease(n);
    return buf;
}

std::string family_name(CTFontRef f)
{
    CFStringRef n = CTFontCopyFamilyName(f);
    if (!n)
        return std::string();
    char buf[256] = {};
    CFStringGetCString(n, buf, sizeof buf, kCFStringEncodingUTF8);
    CFRelease(n);
    return buf;
}

// The face as an sfnt of its own: every table CoreText has for it, 4-byte aligned, checksums left zero (no reader
// DIL uses checks them).
dil::font::Face* face_of(CTFontRef f)
{
    if (!f)
        return nullptr;
    const std::string name = "coretext:" + ps_name(f);
    if (name == "coretext:" || name.find("AppleColorEmoji") != std::string::npos)
        return nullptr;
    if (dil::font::Face* known = dil::font::find_named(name.c_str()))
        return known;
    CGFontRef cg = CTFontCopyGraphicsFont(f, nullptr);
    if (!cg)
        return nullptr;
    CFArrayRef tags = CGFontCopyTableTags(cg);
    dil::font::Face* face = nullptr;
    if (tags)
    {
        const CFIndex n = CFArrayGetCount(tags);
        struct Table { uint32_t tag; CFDataRef data; };
        std::vector<Table> tables;
        bool cff = false, sbix_only = false, glyf = false;
        for (CFIndex i = 0; i < n; ++i)
        {
            const uint32_t tag = (uint32_t)(uintptr_t)CFArrayGetValueAtIndex(tags, i);
            CFDataRef d = CGFontCopyTableForTag(cg, tag);
            if (!d)
                continue;
            tables.push_back({ tag, d });
            cff  = cff || tag == 'CFF ';
            glyf = glyf || tag == 'glyf';
            sbix_only = sbix_only || tag == 'sbix';
        }
        // Only outlines stb_truetype draws: TrueType (glyf) or CFF. Apple Color Emoji is sbix bitmaps, and macOS 26's
        // PingFang and other system faces are `hvgl` outlines -- none of those is handed over.
        (void)sbix_only;
        if (!tables.empty() && (glyf || cff))
        {
            std::sort(tables.begin(), tables.end(), [](const Table& a, const Table& b) { return a.tag < b.tag; });
            const uint32_t count = (uint32_t)tables.size();
            uint32_t pow2 = 1, log2 = 0;
            while (pow2 * 2 <= count) { pow2 *= 2; ++log2; }
            std::vector<uint8_t> out;
            put32(out, cff ? 0x4F54544Fu /* OTTO */ : 0x00010000u);
            put16(out, count);
            put16(out, pow2 * 16);
            put16(out, log2);
            put16(out, count * 16 - pow2 * 16);
            uint32_t at = 12 + 16 * count;
            for (const Table& t : tables)
            {
                const uint32_t len = (uint32_t)CFDataGetLength(t.data);
                put32(out, t.tag);
                put32(out, 0);
                put32(out, at);
                put32(out, len);
                at += (len + 3) & ~3u;
            }
            for (const Table& t : tables)
            {
                const uint8_t* p = CFDataGetBytePtr(t.data);
                out.insert(out.end(), p, p + CFDataGetLength(t.data));
                while (out.size() & 3)
                    out.push_back(0);
            }
            face = dil::font::load_named(name.c_str(), out.data(), out.size(), true);
        }
        for (const Table& t : tables)
            CFRelease(t.data);
        CFRelease(tags);
    }
    CGFontRelease(cg);
    return face;
}

// CoreText's weight trait (-1..1) for an OpenType weight.
CGFloat ct_weight(int w)
{
    if (w <= 100) return -0.8;
    if (w <= 200) return -0.6;
    if (w <= 300) return -0.4;
    if (w <= 400) return 0.0;
    if (w <= 500) return 0.23;
    if (w <= 600) return 0.3;
    if (w <= 700) return 0.4;
    if (w <= 800) return 0.56;
    return 0.62;
}

std::string mac_family_for(const std::string& family)
{
    if (family == "serif")
        return "Times New Roman";
    if (family == "monospace" || family == "mono")
        return "Menlo";
    if (family == "cursive")
        return "Apple Chancery";
    if (family == "fantasy")
        return "Papyrus";
    return family;
}

bool system_family(const std::string& f)
{
    return f == "sans-serif" || f == "sans" || f == "system-ui" || f == "-apple-system" || f == "SF Pro" ||
           f == "SF Pro Text" || f == "SF Pro Display" || f == "Segoe UI" || f == "Segoe UI Variable";
}

// Whether b is a's own file at another instance of its variation axes: a
// variable font (it has `fvar`) read from the same file. Two faces of one
// .ttc are one file too, but have no `fvar`, and are faces of their own.
bool same_variable_file(CTFontRef a, CTFontRef b)
{
    CFURLRef ua = (CFURLRef)CTFontCopyAttribute(a, kCTFontURLAttribute);
    CFURLRef ub = (CFURLRef)CTFontCopyAttribute(b, kCTFontURLAttribute);
    const bool same = ua && ub && CFEqual(ua, ub);
    if (ua)
        CFRelease(ua);
    if (ub)
        CFRelease(ub);
    if (!same)
        return false;
    bool variable = false;
    if (CGFontRef cg = CTFontCopyGraphicsFont(a, nullptr))
    {
        if (CFDataRef fvar = CGFontCopyTableForTag(cg, 'fvar'))
        {
            variable = true;
            CFRelease(fvar);
        }
        CGFontRelease(cg);
    }
    return variable;
}

// A named family at a weight and slant, through a descriptor; null when it is
// not installed (CoreText would offer some other family).
CTFontRef named_font(const std::string& name, int weight, bool italic)
{
    NSDictionary* traits = @{
        (__bridge NSString*)kCTFontWeightTrait : @(ct_weight(weight)),
        (__bridge NSString*)kCTFontSymbolicTrait : @(italic ? kCTFontItalicTrait : 0),
    };
    NSDictionary* attrs = @{
        (__bridge NSString*)kCTFontFamilyNameAttribute : [NSString stringWithUTF8String:name.c_str()] ?: @"",
        (__bridge NSString*)kCTFontTraitsAttribute : traits,
    };
    CTFontDescriptorRef d = CTFontDescriptorCreateWithAttributes((__bridge CFDictionaryRef)attrs);
    CTFontRef f = CTFontCreateWithFontDescriptor(d, 13.0, nullptr);
    CFRelease(d);
    if (f && strcasecmp(family_name(f).c_str(), name.c_str()) != 0)
    {
        CFRelease(f);
        f = nullptr;
    }
    return f;
}

// A family at a weight and slant, or null when CoreText would only offer another family instead.
dil::font::Face* resolve_mac_face(const char* family, int weight, bool italic)
{
    if (!family || !*family)
        return nullptr;
    const std::string asked = family;
    const bool        plain = weight == 400 && !italic;
    CTFontRef f = nullptr;
    CTFontRef regular = nullptr;   // the family at 400 upright, when something else was asked
    if (system_family(asked))
    {
        // The system UI font (SF), at the weight asked for.
        f = CTFontCreateUIFontForLanguage(kCTFontUIFontSystem, 13.0, nullptr);
        if (f && !plain)
        {
            // The UI font's weight and slant, where CoreText has a face for them.
            CTFontSymbolicTraits want = italic ? kCTFontItalicTrait : 0;
            if (weight >= 600)
                want |= kCTFontBoldTrait;
            if (want)
                if (CTFontRef g = CTFontCreateCopyWithSymbolicTraits(f, 0.0, nullptr, want, want))
                {
                    regular = f;
                    f = g;
                }
        }
    }
    else
    {
        // A named family that is not installed must not become some other font.
        const std::string name = mac_family_for(asked);
        f = named_font(name, weight, italic);
        if (f && !plain)
            regular = named_font(name, 400, false);
    }
    // A variable font -- SF, a variable family the user installed -- comes over
    // at its default instance only (face_of() copies its tables, not an
    // instance). Another weight or slant of the same file was then a face of its
    // own, drawn at that instance all the same: SF Bold was SF Regular. It is
    // the regular face instead, which dil::font thickens and slants, as it
    // does a phone's one variable Roboto (review 2026-11-08).
    if (f && regular && same_variable_file(regular, f))
    {
        CFRelease(f);
        f = regular;
        regular = nullptr;
    }
    if (regular)
        CFRelease(regular);
    if (!f)
        return nullptr;
    dil::font::Face* face = face_of(f);
    CFRelease(f);
    return face;
}

} // namespace

// The font CoreText would draw the code point with, after the system UI font: CJK, symbols.
dil::font::Face* fallback_face(char32_t cp)
{
    static CTFontRef base = CTFontCreateUIFontForLanguage(kCTFontUIFontSystem, 13.0, nullptr);
    if (!base)
        return nullptr;
    UniChar u[2];
    CFIndex n = 1;
    if (cp > 0xFFFF)
    {
        const char32_t v = cp - 0x10000;
        u[0] = (UniChar)(0xD800 + (v >> 10));
        u[1] = (UniChar)(0xDC00 + (v & 0x3FF));
        n = 2;
    }
    else
        u[0] = (UniChar)cp;
    CFStringRef s = CFStringCreateWithCharacters(nullptr, u, n);
    CTFontRef f = CTFontCreateForString(base, s, CFRangeMake(0, n));
    CFRelease(s);
    if (!f)
        return nullptr;
    auto try_font = [&](CTFontRef c) -> dil::font::Face* {
        CGGlyph g[2] = {};
        return CTFontGetGlyphsForCharacters(c, u, g, n) && g[0] != 0 ? face_of(c) : nullptr;
    };
    // CoreText's own choice first; when that is a face stb_truetype cannot draw, the system's cascade list for the
    // user's languages, then the families that have long carried CJK and symbols with drawable outlines.
    dil::font::Face* face = try_font(f);
    CFRelease(f);
    if (!face)
    {
        CFArrayRef langs = CFLocaleCopyPreferredLanguages();
        CFArrayRef list  = CTFontCopyDefaultCascadeListForLanguages(base, langs);
        if (langs)
            CFRelease(langs);
        for (CFIndex i = 0; list && !face && i < CFArrayGetCount(list); ++i)
        {
            CTFontRef c = CTFontCreateWithFontDescriptor((CTFontDescriptorRef)CFArrayGetValueAtIndex(list, i), 13.0, nullptr);
            if (c)
            {
                face = try_font(c);
                CFRelease(c);
            }
        }
        if (list)
            CFRelease(list);
    }
    static const char* const kFamilies[] = { "Hiragino Sans", "Hiragino Sans GB", "Apple SD Gothic Neo", "Songti SC",
                                             "Heiti SC", "Arial Unicode MS", "Apple Symbols", "STIXGeneral" };
    for (const char* fam : kFamilies)
    {
        if (face)
            break;
        CFStringRef name = CFStringCreateWithCString(nullptr, fam, kCFStringEncodingUTF8);
        CTFontRef c = CTFontCreateWithName(name, 13.0, nullptr);
        CFRelease(name);
        if (c)
        {
            face = try_font(c);
            CFRelease(c);
        }
    }
    return face;
}

namespace mac {
// A system face by family, weight and slant (CoreText), for a host that installs a resolver of its own and still
// wants the system's faces behind it: the preview.
dil::font::Face* system_face(const char* family, int weight, bool italic)
{
    return resolve_mac_face(family, weight, italic);
}
dil::font::Face* fallback_face(char32_t cp) { return dil::desktop::fallback_face(cp); }
} // namespace mac

bool use_system_fonts(float default_px)
{
    dil::font::set_fallback_loader(&fallback_face);
    dil::font::Face* def = resolve_mac_face("sans-serif", 400, false);
    if (!def)
        def = resolve_mac_face("Helvetica Neue", 400, false);
    if (!def)
    {
        dil::log_error("dil", "no system font could be read through CoreText");
        return false;
    }
    dil::font::set_default(def, default_px);
    dil::font::set_default_family("sans-serif");
    dil::font::set_resolver(&resolve_mac_face);
    dil::font::register_face("sans-serif", dil::font::WeightNormal, false, def);
    return true;
}

void use_fluent_faces(bool) {}

} // namespace desktop
} // namespace dil
