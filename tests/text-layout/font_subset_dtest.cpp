// dilc --subset-font (dil/compiler/dil_font_subset.cpp), the cut a GLYPHS font
// gets: read back with stb_truetype, which DIL draws every bundled font with,
// every character kept has the outline and metrics it had, and every other one
// has no glyph.
//
//   .\tests\text-layout\font-subset-dtest.ps1
#include "dil/compiler/dil_font_subset.h"
#include "dil/runtime/dil_case.h"

#include <stdio.h>
#include <stdlib.h>

#include <chrono>
#include <fstream>
#include <iterator>
#include <set>
#include <string>
#include <vector>

#include "dil/test/dil_test.h"

#define STBTT_STATIC
#define STB_TRUETYPE_IMPLEMENTATION
#include "dil/third_party/stb_truetype.h"

namespace {

// A font in the repository, found from where this file is (tests/text-layout).
std::vector<uint8_t> read_font(const char* relative)
{
    std::string root = __FILE__;
    for (int up = 0; up < 3; ++up)
    {
        const size_t slash = root.find_last_of("/\\");
        root = slash == std::string::npos ? "." : root.substr(0, slash);
    }
    std::ifstream f(root + "/" + relative, std::ios::binary);
    return std::vector<uint8_t>(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
}

// Every character the font maps, through stb_truetype's own cmap lookup.
std::vector<int> mapped(const stbtt_fontinfo& f)
{
    std::vector<int> out;
    for (int cp = 1; cp < 0x30000; ++cp)
        if (stbtt_FindGlyphIndex(&f, cp))
            out.push_back(cp);
    return out;
}

bool same_glyph(const stbtt_fontinfo& a, const stbtt_fontinfo& b, int cp, std::string& why)
{
    const int ga = stbtt_FindGlyphIndex(&a, cp), gb = stbtt_FindGlyphIndex(&b, cp);
    if (ga != gb)
    {
        why = "glyph " + std::to_string(ga) + " became " + std::to_string(gb);
        return false;
    }
    int adv_a, lsb_a, adv_b, lsb_b;
    stbtt_GetGlyphHMetrics(&a, ga, &adv_a, &lsb_a);
    stbtt_GetGlyphHMetrics(&b, gb, &adv_b, &lsb_b);
    if (adv_a != adv_b || lsb_a != lsb_b)
    {
        why = "metrics changed";
        return false;
    }
    stbtt_vertex *va = nullptr, *vb = nullptr;
    const int na = stbtt_GetGlyphShape(&a, ga, &va), nb = stbtt_GetGlyphShape(&b, gb, &vb);
    bool same = na == nb;
    for (int i = 0; same && i < na; ++i)
        // cx1 and cy1 are set for cubics (CFF) only.
        same = va[i].type == vb[i].type && va[i].x == vb[i].x && va[i].y == vb[i].y && va[i].cx == vb[i].cx &&
               va[i].cy == vb[i].cy &&
               (va[i].type != STBTT_vcubic || (va[i].cx1 == vb[i].cx1 && va[i].cy1 == vb[i].cy1));
    stbtt_FreeShape(&a, va);
    stbtt_FreeShape(&b, vb);
    if (!same)
        why = "outline changed (" + std::to_string(na) + " vertices, now " + std::to_string(nb) + ")";
    return same;
}

// Cuts `font` down to `keep` and checks the cut against it, character by
// character. Returns the cut's size, 0 when it failed.
size_t check_cut(const char* name, const std::vector<uint8_t>& font, const std::set<uint32_t>& keep,
                 int min_outline_vertices)
{
    std::vector<uint8_t> cut;
    std::string error;
    int kept = 0, total = 0;
    DIL_EXPECT2(dilc::subset_font(font, keep, cut, kept, total, error), std::string(name) + ": " + error);
    if (cut.empty())
        return 0;

    stbtt_fontinfo a, b;
    DIL_EXPECT2(stbtt_InitFont(&a, font.data(), 0) != 0, std::string(name) + ": the original does not load");
    DIL_EXPECT2(stbtt_InitFont(&b, cut.data(), 0) != 0, std::string(name) + ": the cut does not load");
    // Each character's other case is kept with it (a label in capitals draws
    // it), as dil_case.h maps it.
    std::set<uint32_t> want = keep;
    for (uint32_t cp : keep)
    {
        want.insert(dil::ucase::to_upper(cp));
        want.insert(dil::ucase::to_lower(cp));
    }
    int checked = 0, vertices = 0;
    for (int cp : mapped(a))
    {
        char hex[16];
        snprintf(hex, sizeof(hex), " U+%04X", cp);
        if (want.count((uint32_t)cp))
        {
            std::string why;
            const bool same = same_glyph(a, b, cp, why);
            DIL_EXPECT2(same, std::string(name) + hex + ": " + why);
            stbtt_vertex* v = nullptr;
            vertices += stbtt_GetGlyphShape(&b, stbtt_FindGlyphIndex(&b, cp), &v);
            stbtt_FreeShape(&b, v);
            ++checked;
        }
        else
        {
            DIL_EXPECT2(stbtt_FindGlyphIndex(&b, cp) == 0,
                        std::string(name) + hex + " is still there");
        }
    }
    // Kerning between the characters kept is what it was, through GPOS and
    // through the kern table each (stb_truetype reads the second only when a
    // font has no GPOS, and Open Sans's is an empty one).
    int kerned = 0;
    for (uint32_t l : keep)
        for (uint32_t r : keep)
        {
            const int ga = stbtt_FindGlyphIndex(&a, (int)l), ga2 = stbtt_FindGlyphIndex(&a, (int)r);
            const int gb = stbtt_FindGlyphIndex(&b, (int)l), gb2 = stbtt_FindGlyphIndex(&b, (int)r);
            const int ka = stbtt_GetGlyphKernAdvance(&a, ga, ga2);
            DIL_EXPECT2(ka == stbtt_GetGlyphKernAdvance(&b, gb, gb2),
                        std::string(name) + ": kerning of a kept pair changed");
            const int ta = a.kern ? stbtt__GetGlyphKernInfoAdvance(&a, ga, ga2) : 0;
            DIL_EXPECT2(ta == (b.kern ? stbtt__GetGlyphKernInfoAdvance(&b, gb, gb2) : 0),
                        std::string(name) + ": a kept pair's kern-table entry changed");
            kerned += ka != 0 || ta != 0;
        }
    if (kerned)
        printf("%s: %d kerned pairs among the kept characters\n", name, kerned);
    DIL_EXPECT2(checked > 0 && vertices >= min_outline_vertices,
                std::string(name) + ": the kept glyphs have outlines");
    // Only what the cmap holds was asked for and nothing else came back.
    DIL_EXPECT_COMPARE((int)mapped(b).size(), checked);
    printf("%s: %d of %d glyphs, %zu -> %zu bytes\n", name, kept, total, font.size(), cut.size());
    return cut.size();
}

} // namespace

DIL_TEST(FontSubset, what_a_source_writes)
{
    std::set<uint32_t> got;
    std::vector<std::string> unknown;
    dilc::glyphs_written("Text { text: \"\\uf007 caf\xc3\xa9\" } // \xef\x81\x99\n"
                         "Text { text: String.fromCharCode(0xf071) + String.fromCharCode( 61528 , 0XF0D9) }\n"
                         "Text { text: \"\\u{1F600}\\U0001F680\\uD83D\\uDE01 &#xF00C; &#61453;\" }\n"
                         "Text { text: String.fromCharCode(code) }\n",
                         got, &unknown);
    const std::set<uint32_t> want = { 0xF007, 0xE9, 0xF059, 0xF071, 0xF058, 0xF0D9,
                                      0x1F600, 0x1F680, 0x1F601, 0xF00C, 0xF00D };
    DIL_EXPECT(got == want);
    DIL_EXPECT_COMPARE(unknown.size(), (size_t)1);
    if (unknown.size() == 1)
        DIL_EXPECT_COMPARE(unknown[0], std::string("line 4"));
}

// Font Awesome: CFF outlines, an icon font, what GLYPHS is for.
DIL_TEST(FontSubset, cff_icons)
{
    const std::vector<uint8_t> font = read_font("tests/data/fonts/freesolid6.otf");
    DIL_EXPECT2(font.size() > 100000, "cannot read freesolid6.otf");
    if (font.empty())
        return;
    const std::set<uint32_t> keep = { 0x20, 0xF007, 0xF00C, 0xF00D, 0xF058, 0xF071, 0xF0D9, 0xF1F8, 0xF506 };
    const size_t size = check_cut("freesolid6.otf", font, keep, 100);
    DIL_EXPECT2(size > 0 && size < font.size() / 10, "the cut is a fraction of the font");
}

// Open Sans: TrueType outlines, accented letters built from other glyphs.
DIL_TEST(FontSubset, truetype_with_composites)
{
    const std::vector<uint8_t> font = read_font("tests/data/fonts/opensans.ttf");
    DIL_EXPECT2(font.size() > 100000, "cannot read opensans.ttf");
    if (font.empty())
        return;
    // é, ñ and Å are composites in Open Sans; their parts have no character of
    // their own here, so only the closure keeps them.
    // A, V, T and o, for pairs that kern.
    const std::set<uint32_t> keep = { 0x20, 'A', 'V', 'T', 'o', 0xE9, 0xF1, 0xC5, 0x20AC };
    check_cut("opensans.ttf", font, keep, 50);
}

// Every ligature a font's GSUB makes (lookup type 4, or 7 holding one):
// { first glyph, the other components, the ligature }. Read here apart from
// dil_font_subset.cpp's own reading, so the two check each other.
struct Ligature
{
    uint32_t              first;
    std::vector<uint32_t> rest;
    uint32_t              glyph;
};

std::vector<Ligature> ligatures(const std::vector<uint8_t>& font)
{
    std::vector<Ligature> out;
    const uint8_t* p   = font.data();
    const auto     u16 = [&](size_t at) { return (uint32_t)p[at] << 8 | p[at + 1]; };
    const auto     u32 = [&](size_t at) { return u16(at) << 16 | u16(at + 2); };
    const uint32_t gsub = stbtt__find_table(const_cast<uint8_t*>(p), 0, "GSUB");
    if (!gsub)
        return out;
    const size_t list = gsub + u16(gsub + 8);
    for (uint32_t l = 0; l < u16(list); ++l)
    {
        const size_t lk = list + u16(list + 2 + 2 * l);
        for (uint32_t k = 0; k < u16(lk + 4); ++k)
        {
            size_t   s    = lk + u16(lk + 6 + 2 * k);
            uint32_t type = u16(lk);
            if (type == 7)
            {
                type = u16(s + 2);
                s += u32(s + 4);
            }
            if (type != 4)
                continue;
            std::vector<uint32_t> firsts;   // by coverage index
            const size_t cov = s + u16(s + 2);
            if (u16(cov) == 1)
                for (uint32_t i = 0; i < u16(cov + 2); ++i)
                    firsts.push_back(u16(cov + 4 + 2 * i));
            else
                for (uint32_t i = 0; i < u16(cov + 2); ++i)
                    for (uint32_t g = u16(cov + 4 + 6 * i); g <= u16(cov + 6 + 6 * i); ++g)
                        firsts.push_back(g);
            for (uint32_t i = 0; i < u16(s + 4) && i < firsts.size(); ++i)
            {
                const size_t set = s + u16(s + 6 + 2 * i);
                for (uint32_t m = 0; m < u16(set); ++m)
                {
                    const size_t lig = set + u16(set + 2 + 2 * m);
                    Ligature     x{ firsts[i], {}, u16(lig) };
                    for (uint32_t c = 1; c < u16(lig + 2); ++c)
                        x.rest.push_back(u16(lig + 2 + 2 * c));
                    out.push_back(x);
                }
            }
        }
    }
    return out;
}

// Open Sans's ligatures (fi, fl...) are glyphs no character maps: a cut asked
// for its ligatures (GLYPHS LIGATURES) that keeps their letters keeps them,
// and GSUB with them, so HarfBuzz still makes them (dilc review 2026-10-28:
// GSUB was dropped and the ligatures emptied -- for an icon font drawn by
// ligature, Material Icons' "home", its letters).
DIL_TEST(FontSubset, gsub_ligatures_of_kept_letters_are_kept)
{
    const std::vector<uint8_t> font = read_font("tests/data/fonts/opensans.ttf");
    if (font.empty())
        return;
    std::set<uint32_t> keep;
    dilc::glyphs_always_kept(keep);   // printable ASCII
    std::vector<uint8_t> cut;
    std::string error;
    int kept = 0, total = 0;
    DIL_EXPECT2(dilc::subset_font(font, keep, cut, kept, total, error, true), error);
    stbtt_fontinfo a, b;
    stbtt_InitFont(&a, font.data(), 0);
    DIL_EXPECT2(stbtt_InitFont(&b, cut.data(), 0) != 0, "the cut does not load");
    DIL_EXPECT2(stbtt__find_table(cut.data(), 0, "GSUB") != 0, "the cut has no GSUB");
    DIL_EXPECT2(stbtt__find_table(cut.data(), 0, "GDEF") != 0, "the cut has no GDEF");

    std::set<uint32_t> ascii;   // the glyphs of the characters kept
    for (uint32_t cp : keep)
        ascii.insert((uint32_t)stbtt_FindGlyphIndex(&a, (int)cp));
    int checked = 0;
    for (const Ligature& l : ligatures(font))
    {
        bool of_ascii = ascii.count(l.first) != 0;
        for (uint32_t g : l.rest)
            of_ascii = of_ascii && ascii.count(g) != 0;
        if (!of_ascii)
            continue;
        stbtt_vertex *va = nullptr, *vb = nullptr;
        const int na = stbtt_GetGlyphShape(&a, (int)l.glyph, &va), nb = stbtt_GetGlyphShape(&b, (int)l.glyph, &vb);
        stbtt_FreeShape(&a, va);
        stbtt_FreeShape(&b, vb);
        DIL_EXPECT2(na > 0 && nb == na, "ligature glyph " + std::to_string(l.glyph) + " has " +
                                            std::to_string(nb) + " vertices in the cut, " +
                                            std::to_string(na) + " in the font");
        ++checked;
    }
    DIL_EXPECT2(checked > 0, "Open Sans has ligatures of ASCII letters to check");
    printf("opensans.ttf: %d ligatures of kept letters kept\n", checked);
}

// Without LIGATURES a cut leaves them out. Font Awesome has a ligature for
// every icon's name, all of ASCII, which every cut keeps: following them kept
// all 1399 icons, and an app's .exe grew by the 900 KB (2026-10-28).
DIL_TEST(FontSubset, ligatures_left_out_unless_asked)
{
    const std::vector<uint8_t> font = read_font("tests/data/fonts/freesolid6.otf");
    if (font.empty())
        return;
    std::set<uint32_t> keep = { 0xF007, 0xF00C };
    dilc::glyphs_always_kept(keep);   // printable ASCII
    std::vector<uint8_t> cut;
    std::string error;
    int kept = 0, total = 0;
    DIL_EXPECT2(dilc::subset_font(font, keep, cut, kept, total, error), error);
    DIL_EXPECT2(cut.size() < font.size() / 10, "the cut is " + std::to_string(cut.size() / 1024) + " KB of " +
                                                    std::to_string(font.size() / 1024) + " KB");
    DIL_EXPECT2(kept < total / 4, std::to_string(kept) + " of " + std::to_string(total) + " glyphs kept");
    DIL_EXPECT2(stbtt__find_table(cut.data(), 0, "GSUB") == 0, "the cut has GSUB");
    DIL_EXPECT2(stbtt__find_table(cut.data(), 0, "GDEF") == 0, "the cut has GDEF");
}

// An icon written as plain ASCII -- an app's buttons write text: "+" in Font
// Awesome, whose "+" is its plus icon -- is kept, though no scan can tell it
// from other text: every cut keeps printable ASCII.
DIL_TEST(FontSubset, ascii_icons_are_kept)
{
    const std::vector<uint8_t> font = read_font("tests/data/fonts/freesolid6.otf");
    if (font.empty())
        return;
    std::set<uint32_t> keep;
    dilc::glyphs_written("Button { text: \"+\"; font.family: App.fontAwesomeName }\n", keep);
    dilc::glyphs_always_kept(keep);
    std::vector<uint8_t> cut;
    std::string error;
    int kept = 0, total = 0;
    DIL_EXPECT2(dilc::subset_font(font, keep, cut, kept, total, error), error);
    stbtt_fontinfo a, b;
    stbtt_InitFont(&a, font.data(), 0);
    stbtt_InitFont(&b, cut.data(), 0);
    std::string why;
    DIL_EXPECT2(stbtt_FindGlyphIndex(&b, '+') != 0 && same_glyph(a, b, '+', why), "the plus is drawn: " + why);
    DIL_EXPECT2(stbtt_FindGlyphIndex(&b, '-') != 0 && stbtt_FindGlyphIndex(&b, 'x') != 0, "and the rest of ASCII is there");
}

// A letter the sources write in one case is kept in the other too: a label in
// capitals draws "AÇÃO" from the "ação" written (dilc review 2026-10-28b).
DIL_TEST(FontSubset, the_other_case_is_kept)
{
    const std::vector<uint8_t> font = read_font("tests/data/fonts/opensans.ttf");
    if (font.empty())
        return;
    std::vector<uint8_t> cut;
    std::string error;
    int kept = 0, total = 0;
    DIL_EXPECT2(dilc::subset_font(font, { 0xE7, 0xE3, 0xC9 }, cut, kept, total, error), error);   // ç ã É
    stbtt_fontinfo f;
    DIL_EXPECT(stbtt_InitFont(&f, cut.data(), 0) != 0);
    for (int cp : { 0xE7, 0xC7, 0xE3, 0xC3, 0xC9, 0xE9 })
        DIL_EXPECT2(stbtt_FindGlyphIndex(&f, cp) != 0, "U+" + std::to_string(cp) + " is kept");
    DIL_EXPECT2(stbtt_FindGlyphIndex(&f, 0xF1) == 0, "and nothing else");
}

// Characters scattered so far apart that a format 4 cmap would need more than
// its 16-bit length holds (8190 segments): the cut maps them through format 12
// alone, and every one still finds its glyph (dilc review 2026-10-28b: the
// length wrapped). Malgun Gothic, a Windows font, has enough of them; skipped
// where it is not installed.
DIL_TEST(FontSubset, more_segments_than_format_4_holds)
{
    std::vector<uint8_t> font;
    {
        std::ifstream f("C:/Windows/Fonts/malgun.ttf", std::ios::binary);
        font.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
    }
    if (font.empty())
        return;
    stbtt_fontinfo a;
    DIL_EXPECT(stbtt_InitFont(&a, font.data(), 0) != 0);
    std::set<uint32_t> keep;
    bool take = true;
    for (int cp = 0x100; cp < 0xFFFF; ++cp)
        if (stbtt_FindGlyphIndex(&a, cp) && !dil::ucase::is_letter((uint32_t)cp))
        {
            // Every other one, so no two kept are neighbours.
            if (take && !keep.count((uint32_t)cp - 1))
                keep.insert((uint32_t)cp);
            take = !take;
        }
    DIL_EXPECT2(keep.size() > 8200, "malgun.ttf maps " + std::to_string(keep.size()) + " scattered characters");
    std::vector<uint8_t> cut;
    std::string error;
    int kept = 0, total = 0;
    DIL_EXPECT2(dilc::subset_font(font, keep, cut, kept, total, error), error);
    stbtt_fontinfo b;
    DIL_EXPECT(stbtt_InitFont(&b, cut.data(), 0) != 0);
    int found = 0;
    for (uint32_t cp : keep)
        found += stbtt_FindGlyphIndex(&b, (int)cp) == stbtt_FindGlyphIndex(&a, (int)cp) ? 1 : 0;
    DIL_EXPECT_COMPARE(found, (int)keep.size());
}

// Review 2026-11-04 (sixth pass): a format 12 cmap whose group count says far
// more than the table holds was trimmed one group at a time -- some four
// billion steps for a count of 0xFFFFFFFF -- before every character's lookup.
DIL_TEST(FontSubset, a_format_12_group_count_past_the_table_is_cut_at_once)
{
    auto be16 = [](std::vector<uint8_t>& v, uint32_t x) {
        v.push_back((uint8_t)(x >> 8));
        v.push_back((uint8_t)x);
    };
    auto be32 = [&](std::vector<uint8_t>& v, uint32_t x) {
        be16(v, x >> 16);
        be16(v, x & 0xFFFF);
    };
    // Two empty TrueType glyphs; 'A' maps to glyph 1 through the one group there is.
    std::vector<uint8_t> head(54, 0), maxp, cmap, loca, glyf;
    be32(maxp, 0x00005000);
    be16(maxp, 2);
    be16(cmap, 0);
    be16(cmap, 1);
    be16(cmap, 3);
    be16(cmap, 10);
    be32(cmap, 12);
    be16(cmap, 12);
    be16(cmap, 0);
    be32(cmap, 28);
    be32(cmap, 0);
    be32(cmap, 0xFFFFFFFFu);   // the count: one group follows
    be32(cmap, 0x41);
    be32(cmap, 0x41);
    be32(cmap, 1);
    for (int i = 0; i < 3; ++i)
        be16(loca, 0);
    const std::pair<const char*, std::vector<uint8_t>*> tables[] = {
        { "cmap", &cmap }, { "glyf", &glyf }, { "head", &head }, { "loca", &loca }, { "maxp", &maxp },
    };
    std::vector<uint8_t> font;
    be32(font, 0x00010000);
    be16(font, 5);
    be16(font, 64);
    be16(font, 2);
    be16(font, 16);
    size_t at = 12 + 16 * 5;
    for (const auto& t : tables)
    {
        font.insert(font.end(), t.first, t.first + 4);
        be32(font, 0);
        be32(font, (uint32_t)at);
        be32(font, (uint32_t)t.second->size());
        at += t.second->size();
    }
    for (const auto& t : tables)
        font.insert(font.end(), t.second->begin(), t.second->end());

    std::vector<uint8_t> cut;
    std::string error;
    int kept = 0, total = 0;
    const auto t0 = std::chrono::steady_clock::now();
    DIL_EXPECT2(dilc::subset_font(font, { 0x41 }, cut, kept, total, error), error);
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    DIL_EXPECT2(ms < 1000.0, "the cut took " + std::to_string((int)ms) + " ms");
    DIL_EXPECT_COMPARE(kept, 2);   // .notdef and 'A'
}

// Nothing the font has: a cut that still loads, with nothing mapped.
DIL_TEST(FontSubset, nothing_kept)
{
    const std::vector<uint8_t> font = read_font("tests/data/fonts/freesolid6.otf");
    if (font.empty())
        return;
    std::vector<uint8_t> cut;
    std::string error;
    int kept = 0, total = 0;
    DIL_EXPECT2(dilc::subset_font(font, { 0x10FFFD }, cut, kept, total, error), error);
    stbtt_fontinfo f;
    DIL_EXPECT(stbtt_InitFont(&f, cut.data(), 0) != 0);
    DIL_EXPECT_COMPARE(kept, 1);   // .notdef
    DIL_EXPECT(mapped(f).empty());
}

DIL_TEST(FontSubset, refuses_what_it_cannot_cut)
{
    std::vector<uint8_t> cut;
    std::string error;
    int kept = 0, total = 0;
    const std::vector<uint8_t> ttc = { 't', 't', 'c', 'f', 0, 1, 0, 0, 0, 0, 0, 0 };
    DIL_EXPECT(!dilc::subset_font(ttc, { 0x41 }, cut, kept, total, error) && !error.empty());
    const std::vector<uint8_t> junk(64, 0x55);
    DIL_EXPECT(!dilc::subset_font(junk, { 0x41 }, cut, kept, total, error) && !error.empty());
    // Cut short anywhere: refused or cut, never a crash.
    const std::vector<uint8_t> font = read_font("tests/data/fonts/opensans.ttf");
    for (size_t n = 0; n < font.size(); n += font.size() / 97 + 1)
    {
        const std::vector<uint8_t> part(font.begin(), font.begin() + (long)n);
        dilc::subset_font(part, { 0x41, 0xE9 }, cut, kept, total, error);
    }
}
