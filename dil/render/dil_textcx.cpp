// DIL - complex text. See dil_textcx.h.
//
// One paragraph at a time:
//
//   1. the characters, each with its byte offset in the caller's text;
//   2. UAX #9: an embedding level for each (dil_bidi.cpp);
//   3. runs: stretches of one level, one face, one size and style, and, when
//      shaping, one script -- the characters mirrored where an odd level asks;
//   4. each run shaped, by HarfBuzz or, without it, a glyph per character, into
//      glyphs in the order they are drawn (a right-to-left run comes out reversed);
//   5. clusters: the glyphs that cannot be pulled apart, in logical order, each
//      with its width, which is what lines are broken between;
//   6. lines filled greedily at break opportunities (UAX #14, dil_linebreak.h);
//   7. each line put in visual order (L1, L2) and written as placed glyphs and
//      cluster boxes in the Layout.
#ifdef DIL_TEXT_BIDI

#include "dil/render/dil_textcx.h"

#include <math.h>
#include <string.h>

#include <algorithm>
#include <unordered_map>
#include <vector>

#include "dil/render/dil_bidi.h"
#include "dil/render/dil_linebreak.h"
#include "dil/render/dil_font_detail.h"
#include "dil/runtime/dil_case.h"

#ifdef DIL_TEXT_SHAPING
#include "hb.h"
#include "hb-ot.h"
#endif

namespace dil {
namespace font {
namespace cx {

namespace {

using detail::Res;

constexpr char32_t kEllipsis = 0x2026;

//-----------------------------------------------------------------------------
// What needs this path
//-----------------------------------------------------------------------------

#ifdef DIL_TEXT_SHAPING
// Scripts whose characters are not one glyph each, and the marks and joiners that
// go with any script.
bool shaped_cp(char32_t c)
{
    return (c >= 0x0300 && c <= 0x036F) ||                 // combining diacritics
           (c >= 0x0590 && c <= 0x109F) ||                 // Hebrew .. Myanmar (Georgian is no exception worth a test)
           (c >= 0x1100 && c <= 0x11FF) ||                 // Hangul Jamo: composed into syllables
           (c >= 0x1700 && c <= 0x1AFF) ||                 // Philippine scripts, Khmer, Mongolian, Limbu .. Tai Tham
           (c >= 0x1B00 && c <= 0x1C7F) ||                 // Balinese .. Ol Chiki
           (c >= 0x1CD0 && c <= 0x1DFF) ||                 // Vedic, phonetic extensions marks
           (c >= 0x200C && c <= 0x200D) ||                 // ZWNJ, ZWJ
           (c >= 0x20D0 && c <= 0x20FF) ||                 // marks for symbols
           (c >= 0xA800 && c <= 0xAAFF) ||                 // Syloti Nagri .. Cham
           (c >= 0xABC0 && c <= 0xABFF) ||                 // Meetei Mayek
           (c >= 0xFB1D && c <= 0xFDFF) ||                 // Hebrew and Arabic presentation forms
           (c >= 0xFE00 && c <= 0xFE2F) ||                 // variation selectors, half marks
           (c >= 0xFE70 && c <= 0xFEFF) ||                 // Arabic presentation forms B
           (c >= 0x11000 && c <= 0x11FFF) ||               // Brahmic scripts of the SMP
           (c >= 0x1E800 && c <= 0x1EFFF) ||               // Mende Kikakui .. Arabic Mathematical
           (c >= 0x1F1E6 && c <= 0x1F1FF) ||               // regional indicators (flags)
           (c >= 0xE0020 && c <= 0xE007F) ||               // tag characters
           (c >= 0xE0100 && c <= 0xE01EF);                 // variation selectors supplement
}
#else
bool shaped_cp(char32_t) { return false; }
#endif

#ifdef DIL_TEXT_EMOJI
bool emoji_cp(char32_t c)
{
    return c == 0x203C || c == 0x2049 || c == 0x2122 || c == 0x2139 || (c >= 0x2194 && c <= 0x21AA) ||
           (c >= 0x231A && c <= 0x23FF) || c == 0x24C2 || (c >= 0x25AA && c <= 0x25FE) ||
           (c >= 0x2600 && c <= 0x27BF) || c == 0x2934 || c == 0x2935 || (c >= 0x2B05 && c <= 0x2B55) ||
           c == 0x3030 || c == 0x303D || c == 0x3297 || c == 0x3299 || (c >= 0x1F000 && c <= 0x1FAFF);
}
#else
bool emoji_cp(char32_t) { return false; }
#endif

bool bidi_cp(char32_t c)
{
    if (c < 0x0590)
        return false;
    switch (bidi::class_of(c))
    {
    case bidi::R: case bidi::AL: case bidi::AN:
    case bidi::LRE: case bidi::LRO: case bidi::RLE: case bidi::RLO: case bidi::PDF:
    case bidi::LRI: case bidi::RLI: case bidi::FSI: case bidi::PDI:
        return true;
    default:
        return false;
    }
}

inline bool is_blank(char32_t c) { return c == ' ' || c == '\t' || c == 0x3000; }
// A hard line break inside a paragraph (UAX #14's BK and NL, but '\n', which
// ends the paragraph): it ends its line, and is dropped there as a blank is --
// no face has a glyph for it.
inline bool is_hard_break(char32_t c) { return c == 0x2028 || c == 0x2029 || c == 0x0B || c == 0x0C || c == 0x85; }

//-----------------------------------------------------------------------------
// Shaping
//-----------------------------------------------------------------------------

struct SGlyph
{
    uint32_t gid;
    uint32_t cluster;       // index of the first character it stands for, in the paragraph
    float    adv, xo, yo;   // px; yo is up
};

struct Run
{
    uint32_t cp0 = 0, cp1 = 0;
    uint8_t  level = 0;
    Face*    face  = nullptr;
    Face*    ref   = nullptr;   // the face the style asked for: the baseline everything sits on
    float    px    = 0.0f;
    int      bold  = 0;
    bool     slant = false;
    bool     smcp  = false;  // Font.SmallCaps by the face's own small capitals
    uint32_t script = 0;     // hb_script_t, 0 until a character decides
    std::vector<SGlyph> g;   // in the order drawn
};

#ifdef DIL_TEXT_SHAPING

struct HbFace
{
    hb_blob_t* blob = nullptr;
    hb_face_t* face = nullptr;
    hb_font_t* font = nullptr;
    int        smcp = -1;   // has OpenType small capitals: -1 not asked yet
};

HbFace* hb_for(Face* f)
{
    static std::unordered_map<uint32_t, HbFace> cache;
    const uint32_t id = detail::face_id(f);
    auto it = cache.find(id);
    if (it != cache.end())
        return &it->second;
    HbFace h;
    size_t         size = 0;
    int            off  = 0;
    const uint8_t* data = detail::file_bytes(f, &size, &off);
    if (data && size)
    {
        h.blob = hb_blob_create((const char*)data, (unsigned)size, HB_MEMORY_MODE_READONLY, nullptr, nullptr);
        // Face 0 of a collection: the one load_memory() always initialises
        // stb on (dil_font.cpp). If a face other than the first is ever
        // loaded, this must take face_index_of()'s index too, or HarfBuzz's
        // glyph ids are another face's (`off` is that face's offset).
        (void)off;
        h.face = hb_face_create(h.blob, 0);
        h.font = hb_font_create(h.face);
        const int upem = (int)hb_face_get_upem(h.face);
        hb_font_set_scale(h.font, upem, upem);
    }
    return &cache.emplace(id, h).first->second;
}

inline bool script_common(uint32_t s)
{
    return s == HB_SCRIPT_COMMON || s == HB_SCRIPT_INHERITED || s == HB_SCRIPT_UNKNOWN || s == 0;
}

uint32_t script_of(char32_t cp)
{
    return (uint32_t)hb_unicode_script(hb_unicode_funcs_get_default(), (hb_codepoint_t)cp);
}

// Whether the face has small capitals of its own (OpenType smcp), asked once.
bool face_has_smcp(Face* f)
{
    HbFace* h = f ? hb_for(f) : nullptr;
    if (!h || !h->face)
        return false;
    if (h->smcp < 0)
    {
        h->smcp = 0;
        hb_tag_t     tags[64];
        unsigned int start = 0, count = 64;
        while (count == 64 && !h->smcp)
        {
            count = 64;
            hb_ot_layout_table_get_feature_tags(h->face, HB_OT_TAG_GSUB, start, &count, tags);
            for (unsigned int i = 0; i < count; ++i)
                if (tags[i] == HB_TAG('s', 'm', 'c', 'p'))
                    h->smcp = 1;
            start += count;
        }
    }
    return h->smcp > 0;
}

#else
inline bool script_common(uint32_t) { return true; }
uint32_t    script_of(char32_t) { return 0; }
bool        face_has_smcp(Face*) { return false; }
#endif

int substitute_gid(Face* f)
{
    int g = detail::glyph_of(f, 0xFFFD);
    return g ? g : detail::glyph_of(f, '?');
}

// A left-to-right run's pairs, kerned as a plain line is: each glyph that
// takes room takes its kerning to the next. Right to left is left alone, since
// nothing here says what a pair does in that direction.
void kern_run(Run& r)
{
    if ((r.level & 1) || !kerning())
        return;
    for (size_t i = 0; i + 1 < r.g.size(); ++i)
        if (r.g[i].adv > 0.0f && r.g[i + 1].adv > 0.0f)
            r.g[i].adv += detail::kern_px(r.face, (int)r.g[i].gid, (int)r.g[i + 1].gid, r.px);
}

void shape_run(Run& r, const char32_t* shape_cp, const char* lang)
{
    r.g.clear();
    const uint32_t n = r.cp1 - r.cp0;
    const float    k = detail::unit_scale(r.face, r.px);
    const float    bold_extra = r.bold ? embolden_by(r.px, r.bold) : 0.0f;

#ifdef DIL_TEXT_SHAPING
    HbFace* h = hb_for(r.face);
    if (h && h->font)
    {
        hb_buffer_t* buf = hb_buffer_create();
        hb_buffer_add_utf32(buf, (const uint32_t*)shape_cp + r.cp0, (int)n, 0, (int)n);
        hb_buffer_set_direction(buf, (r.level & 1) ? HB_DIRECTION_RTL : HB_DIRECTION_LTR);
        if (r.script && r.script != HB_SCRIPT_COMMON)
            hb_buffer_set_script(buf, (hb_script_t)r.script);
        if (lang && *lang)
            hb_buffer_set_language(buf, hb_language_from_string(lang, -1));
        hb_buffer_set_cluster_level(buf, HB_BUFFER_CLUSTER_LEVEL_MONOTONE_GRAPHEMES);
        // With kerning off (set_kerning), off here too: what a plain line does.
        // Font.SmallCaps by the face's own small capitals: smcp on.
        hb_feature_t feats[2];
        unsigned     nf = 0;
        if (!kerning())
            feats[nf++] = { HB_TAG('k', 'e', 'r', 'n'), 0, 0, (unsigned)-1 };
        if (r.smcp)
            feats[nf++] = { HB_TAG('s', 'm', 'c', 'p'), 1, 0, (unsigned)-1 };
        hb_shape(h->font, buf, nf ? feats : nullptr, nf);

        unsigned           count = 0;
        hb_glyph_info_t*     info = hb_buffer_get_glyph_infos(buf, &count);
        hb_glyph_position_t* pos  = hb_buffer_get_glyph_positions(buf, &count);
        r.g.reserve(count);
        const int subst = substitute_gid(r.face);
        for (unsigned i = 0; i < count; ++i)
        {
            SGlyph g;
            g.gid     = info[i].codepoint;
            g.cluster = r.cp0 + info[i].cluster;
            g.adv     = (float)pos[i].x_advance * k;
            g.xo      = (float)pos[i].x_offset * k;
            g.yo      = (float)pos[i].y_offset * k;
            if (g.gid == 0 && subst)
            {
                g.gid = (uint32_t)subst;
                g.adv = detail::glyph_advance_px(r.face, subst, r.px);
            }
            if (g.adv > 0.0f)
                g.adv += bold_extra;
            r.g.push_back(g);
        }
        hb_buffer_destroy(buf);
        // HarfBuzz did GPOS; a face whose pairs are in the kern table it is
        // built without (Open Sans) is kerned here.
        if (detail::kerns_by_table(r.face))
            kern_run(r);
        return;
    }
#endif
    (void)lang;
    (void)k;

    // No shaper: a glyph for each character, in logical order, then reversed
    // for an odd level so the run comes out in the order it is drawn.
    const int subst = substitute_gid(r.face);
    for (uint32_t i = 0; i < n; ++i)
    {
        const char32_t cp = shape_cp[r.cp0 + i];
        SGlyph g;
        int gid = detail::glyph_of(r.face, cp);
        if (!gid)
            gid = subst;
        g.gid     = (uint32_t)gid;
        g.cluster = r.cp0 + i;
        g.adv     = gid ? detail::glyph_advance_px(r.face, gid, r.px) : 0.0f;
        g.xo = g.yo = 0.0f;
        // Characters that draw nothing and take no room.
        if (cp == 0x200B || cp == 0x200C || cp == 0x200D || cp == 0x200E || cp == 0x200F ||
            cp == 0x061C || (cp >= 0x202A && cp <= 0x202E) || (cp >= 0x2066 && cp <= 0x2069) ||
            cp == 0xFEFF || cp == 0x2060)
            g.adv = 0.0f;
        if (g.adv > 0.0f)
            g.adv += bold_extra;
        r.g.push_back(g);
    }
    kern_run(r);
    if (r.level & 1)
        std::reverse(r.g.begin(), r.g.end());
}

//-----------------------------------------------------------------------------
// Breaking
//-----------------------------------------------------------------------------

// brk[i]: a line may break before character i (1), or must (2, after a hard
// line break inside the paragraph -- U+2028, VT, FF, NEL); brk[n] is true.
// UAX #14, every rule (dil_linebreak.h).
void compute_breaks(const char32_t* cp, size_t n, std::vector<char>& brk)
{
    std::vector<uint8_t> out(n + 1);
    linebreak::breaks(cp, n, out.data());
    brk.assign(n + 1, 0);
    for (size_t i = 0; i <= n; ++i)
        brk[i] = (char)out[i];
    brk[n] = 1;
}

//-----------------------------------------------------------------------------
// A paragraph
//-----------------------------------------------------------------------------

struct Cl
{
    uint32_t cp0 = 0, cp1 = 0;   // characters
    int      run = 0;
    uint32_t g0 = 0, g1 = 0;     // glyphs, in the run's own order
    float    w   = 0.0f;
    bool     space = false;
};

struct Par
{
    const Style* st = nullptr;
    std::vector<char32_t> cp, shape_cp;
    std::vector<uint32_t> byte;        // size n + 1: the start of each character, and the end
    std::vector<uint8_t>  level;
    uint8_t               para = 0;
    std::vector<Run>      runs;
    std::vector<Cl>       cl;          // logical order
    std::vector<char>     brk;
    size_t                n = 0;       // real characters; the one past is the ellipsis's
};

// Builds everything up to the clusters. `skip_newlines` drops '\n' from the
// characters (an elided line spans paragraphs).
void build(Par& P, const Style& st, const Span* spans, int ns, const char* base, size_t from, size_t to,
           bool skip_newlines)
{
    P.st = &st;
    const char* s = base + from;
    const char* e = base + to;
    while (s < e)
    {
        char32_t cp = 0;
        const int used = detail::utf8_next(s, e, &cp);
        if (cp != U'\r' && !(skip_newlines && cp == U'\n'))
        {
            P.cp.push_back(cp);
            P.byte.push_back((uint32_t)(s - base));
        }
        s += used;
    }
    P.n = P.cp.size();
    P.byte.push_back((uint32_t)to);
    // The ellipsis's own, one past the end.
    P.cp.push_back(kEllipsis);
    P.byte.push_back((uint32_t)to);

    const size_t n = P.n;
    P.level.assign(n + 1, 0);
    const int dir = st.dir == 1 ? bidi::kLtr : st.dir == 2 ? bidi::kRtl : bidi::kAuto;
    P.para = n ? bidi::resolve(P.cp.data(), n, dir, st.rtl_default, P.level.data())
               : (uint8_t)(st.dir == 2 || (st.dir == 0 && st.rtl_default) ? 1 : 0);
    P.level[n] = P.para;

    // Mirrored characters at odd levels. A tab is shaped as a space: no face
    // has a glyph for it, and the shaper's notdef drew a box.
    P.shape_cp = P.cp;
    for (size_t i = 0; i < n; ++i)
    {
        if (P.cp[i] == U'\t')
            P.shape_cp[i] = U' ';
        else if (P.level[i] & 1)
            if (const char32_t m = bidi::mirror(P.cp[i]))
                P.shape_cp[i] = m;
    }

    // Runs.
    auto inherits = [&](size_t i) {
        const char32_t c = P.cp[i];
        const bidi::Class k = bidi::class_of(c);
        return k == bidi::NSM || k == bidi::BN || c == 0x200D || c == 0x200C ||
               (c >= 0xFE00 && c <= 0xFE0F) || (c >= 0xE0100 && c <= 0xE01EF) || (c >= 0x1F3FB && c <= 0x1F3FF) ||
               (c >= 0xE0020 && c <= 0xE007F) || c == 0x20E3;
    };
    // Font.SmallCaps: by the face's own small capitals where it has them;
    // otherwise a lowercase letter is shaped as its capital in a run at 70%
    // of the size, as the plain path draws it.
    const bool smcp = st.small_caps && face_has_smcp(st.face);
    for (size_t i = 0; i < n + 1; ++i)
    {
        const bool virt = i == n;
        Res r = detail::resolve_at(st, spans, ns, P.byte[virt && i ? i - 1 : i]);
        if (!virt && st.small_caps && !smcp && P.cp[i] >= U'a')
        {
            const char32_t up = (char32_t)ucase::to_upper((uint32_t)P.cp[i]);
            if (up != P.cp[i])
            {
                P.shape_cp[i] = up;
                r.px *= 0.7f;
            }
        }
        Face* f = r.face;
        if (!virt)
        {
            if (!P.runs.empty() && i > 0 && inherits(i) && !virt)
                f = P.runs.back().face;
            else
                f = detail::face_for_cp(r.face, P.cp[i]);
        }
        const uint32_t sc = virt ? 0 : script_of(P.cp[i]);
        bool same = false;
        if (!P.runs.empty() && !virt)
        {
            Run& cur = P.runs.back();
            same = cur.level == P.level[i] && cur.face == f && cur.px == r.px && cur.bold == r.bold &&
                   cur.slant == r.slant &&
                   (script_common(sc) || script_common(cur.script) || sc == cur.script) && cur.cp1 == i;
            if (same && !script_common(sc) && script_common(cur.script))
                cur.script = sc;
        }
        if (same)
        {
            P.runs.back().cp1 = (uint32_t)(i + 1);
            continue;
        }
        Run run;
        run.cp0 = (uint32_t)i;
        run.cp1 = (uint32_t)(i + 1);
        run.level = P.level[i];
        run.face = f;
        run.ref = r.face;
        run.px = r.px;
        run.bold = r.bold;
        run.slant = r.slant;
        run.smcp = smcp;
        run.script = sc;
        P.runs.push_back(std::move(run));
    }
    // The ellipsis run is the last, and is shaped like the others: when the text's last
    // character was not alone in its run, the loop above gave it a run of its own.

    for (Run& r : P.runs)
    {
        shape_run(r, P.shape_cp.data(), st.lang);
        // font.letterSpacing after every character, and font.wordSpacing
        // after every space: on the first glyph of each cluster met.
        if (st.letter_spacing != 0.0f || st.word_spacing != 0.0f)
        {
            uint32_t prev = (uint32_t)-1;
            for (SGlyph& g : r.g)
            {
                if (g.cluster == prev)
                    continue;
                prev = g.cluster;
                const char32_t c = P.cp[g.cluster];
                g.adv += st.letter_spacing + ((c == U' ' || c == 0xA0) ? st.word_spacing : 0.0f);
            }
        }
    }

    // Clusters, logical order.
    for (size_t ri = 0; ri < P.runs.size(); ++ri)
    {
        const Run& r = P.runs[ri];
        std::vector<Cl> groups;
        for (uint32_t j = 0; j < r.g.size();)
        {
            uint32_t k = j + 1;
            float    w = r.g[j].adv;
            while (k < r.g.size() && r.g[k].cluster == r.g[j].cluster)
                w += r.g[k++].adv;
            Cl c;
            c.cp0 = r.g[j].cluster;
            c.run = (int)ri;
            c.g0 = j;
            c.g1 = k;
            c.w = w;
            groups.push_back(c);
            j = k;
        }
        std::sort(groups.begin(), groups.end(), [](const Cl& a, const Cl& b) { return a.cp0 < b.cp0; });
        for (size_t gi = 0; gi < groups.size(); ++gi)
            groups[gi].cp1 = gi + 1 < groups.size() ? groups[gi + 1].cp0 : r.cp1;
        for (Cl& c : groups)
        {
            c.space = is_blank(P.cp[c.cp0]) || is_hard_break(P.cp[c.cp0]);
            P.cl.push_back(c);
        }
    }
    compute_breaks(P.cp.data(), n, P.brk);
}

//-----------------------------------------------------------------------------
// A line
//-----------------------------------------------------------------------------

// Writes the logical clusters `idx` as one visual line at the end of `out`.
void emit_line(Layout& out, const Par& P, const std::vector<int>& idx)
{
    Line ln;
    ln.cx  = true;
    ln.rtl = (P.para & 1) != 0;
    ln.g_from = (uint32_t)out.glyphs.size();
    ln.c_from = (uint32_t)out.clusters.size();

    const size_t count = idx.size();
    std::vector<uint8_t> lv(count);
    for (size_t k = 0; k < count; ++k)
        lv[k] = P.level[P.cl[(size_t)idx[k]].cp0];
    // L1 over clusters.
    {
        bool reset = true;
        for (size_t k = count; k-- > 0;)
        {
            const bidi::Class c = bidi::class_of(P.cp[P.cl[(size_t)idx[k]].cp0]);
            if (c == bidi::B || c == bidi::S)
            {
                lv[k] = P.para;
                reset = true;
            }
            else if (c == bidi::WS || c == bidi::LRI || c == bidi::RLI || c == bidi::FSI || c == bidi::PDI ||
                     c == bidi::BN)
            {
                if (reset)
                    lv[k] = P.para;
            }
            else
                reset = false;
        }
    }
    std::vector<uint32_t> vis(count);
    if (count)
        bidi::reorder(lv.data(), count, vis.data());

    float pen = 0.0f;
    for (size_t pos = 0; pos < count; ++pos)
    {
        const size_t  k = vis[pos];
        const Cl&     c = P.cl[(size_t)idx[k]];
        const Run&    r = P.runs[(size_t)c.run];
        const float   x0 = pen;
        for (uint32_t g = c.g0; g < c.g1; ++g)
        {
            const SGlyph& sg = r.g[g];
            PlacedGlyph pg;
            pg.face  = r.face;
            pg.gid   = sg.gid;
            pg.x     = pen + sg.xo;
            // A glyph from another face (a fallback) sits on the style's baseline, not its own.
            pg.y     = -sg.yo + (r.ref && r.ref != r.face ? floorf(ascent(r.ref, r.px) + 0.5f) -
                                                              floorf(ascent(r.face, r.px) + 0.5f) : 0.0f);
            pg.px    = r.px;
            // The face its span asked for: the baseline the glyph is put on,
            // which its line's box lines up with every other span's.
            Face* const asked = r.ref ? r.ref : r.face;
            pg.asc   = floorf(ascent(asked, r.px) + 0.5f);
            pg.below = line_height(asked, r.px) - pg.asc;
            pg.byte  = P.byte[c.cp0];
            pg.bold  = (uint8_t)r.bold;
            pg.slant = r.slant;
            pg.blank = c.space;
            out.glyphs.push_back(pg);
            pen += sg.adv;
        }
        Cluster cb;
        cb.byte_from = c.cp0 == P.n ? P.byte[P.n] : P.byte[c.cp0];
        cb.byte_to   = c.cp0 == P.n ? P.byte[P.n] : P.byte[std::min<size_t>(c.cp1, P.n)];
        cb.x0  = x0;
        cb.x1  = pen;
        cb.rtl = (lv[k] & 1) != 0;
        cb.level = lv[k];
        out.clusters.push_back(cb);
    }
    ln.g_to  = (uint32_t)out.glyphs.size();
    ln.c_to  = (uint32_t)out.clusters.size();
    ln.width = pen;

    if (count)
    {
        // The logical range, over the real characters.
        const Cl& a = P.cl[(size_t)idx.front()];
        const Cl& b = P.cl[(size_t)idx.back()];
        ln.from = P.byte[std::min<size_t>(a.cp0, P.n)];
        ln.to   = P.byte[std::min<size_t>(b.cp1, P.n)];
        if (ln.to < ln.from)
            ln.to = ln.from;
    }
    out.lines.push_back(ln);
}

} // namespace

//-----------------------------------------------------------------------------
// The interface
//-----------------------------------------------------------------------------

#ifdef DIL_TEXT_SHAPING
void* hb_font_of(Face* f)
{
    HbFace* h = hb_for(f);
    return h ? (void*)h->font : nullptr;
}
#endif

bool needs_complex(const char* b, const char* e, const Style& st)
{
    if (st.dir == 2)
        return true;
    // Small capitals the face has of its own come from shaping.
    if (st.small_caps && face_has_smcp(st.face))
        return true;
    for (const char* s = b; s < e;)
    {
        if ((unsigned char)*s < 0x80)
        {
            ++s;
            continue;
        }
        char32_t cp = 0;
        s += detail::utf8_next(s, e, &cp);
        if (bidi_cp(cp) || shaped_cp(cp) || emoji_cp(cp))
            return true;
    }
    return false;
}

void layout_paragraph(Layout& out, const Style& st, const Span* spans, int ns, const char* base,
                      size_t from, size_t to, float wrap_w, Wrap wrap)
{
    Par P;
    build(P, st, spans, ns, base, from, to, false);

    const size_t N = P.cl.size() - 0;
    // The ellipsis's cluster is not text.
    std::vector<int> text;
    for (size_t i = 0; i < N; ++i)
        if (P.cl[i].cp0 != P.n)
            text.push_back((int)i);

    const bool breaking = wrap != Wrap::None && wrap_w > 0.0f;
    size_t ls = 0;
    const size_t T = text.size();
    if (T == 0)
    {
        emit_line(out, P, {});
        return;
    }
    // From each cluster on, the first a hard line break comes before (T for
    // none), worked out once: looked for afresh on every line, a long
    // paragraph with none was walked to its end once a line (review 2026-11-06).
    std::vector<size_t> next_hard(T + 1, T);
    for (size_t c = T; c-- > 0;)
        next_hard[c] = P.brk[P.cl[(size_t)text[c]].cp0] == 2 ? c : next_hard[c + 1];
    while (ls < T)
    {
        // A hard line break ends the line whether it wraps or not.
        const size_t hard = ls + 1 < T ? next_hard[ls + 1] : T;
        size_t end = hard;
        if (breaking)
        {
            float  w = 0.0f, trimmed = 0.0f;
            size_t last_brk = (size_t)-1;
            float  trimmed_at_brk = 0.0f;
            size_t c = ls;
            for (; c < hard; ++c)
            {
                const Cl& cl = P.cl[(size_t)text[c]];
                if (c > ls && (wrap == Wrap::Anywhere || P.brk[cl.cp0]))
                {
                    last_brk = c;
                    trimmed_at_brk = trimmed;
                }
                const float after = cl.space ? trimmed : w + cl.w;
                if (!cl.space && after > wrap_w && c > ls)
                {
                    end = last_brk != (size_t)-1 && last_brk > ls ? last_brk : c;
                    // Text.WordWrap breaks only between words: a word wider
                    // than the line runs on to the next place one may break.
                    if (end == c && wrap == Wrap::Word && !P.brk[cl.cp0])
                    {
                        end = hard;
                        for (size_t k = c + 1; k < hard; ++k)
                            if (P.brk[P.cl[(size_t)text[k]].cp0])
                            {
                                end = k;
                                break;
                            }
                    }
                    (void)trimmed_at_brk;
                    break;
                }
                w += cl.w;
                if (!cl.space)
                    trimmed = w;
            }
        }
        // The blanks a break drops are neither drawn nor measured; those at the end of
        // the paragraph are, as in a plain line.
        size_t line_end = end;
        if (end < T)
            while (line_end > ls && P.cl[(size_t)text[line_end - 1]].space)
                --line_end;
        std::vector<int> idx;
        for (size_t c = ls; c < line_end; ++c)
            idx.push_back(text[c]);
        emit_line(out, P, idx);
        // ...and the blanks a break dropped are skipped -- but not those that
        // start the line after a hard break, which are the text's own.
        size_t next = end;
        while (next < T && next > ls && end != hard && P.cl[(size_t)text[next]].space)
            ++next;
        if (next == ls)
            next = end > ls ? end : ls + 1;
        ls = next;
    }
}

void layout_elided(Layout& out, const Style& st, const Span* spans, int ns, const char* base, size_t from,
                   size_t to, float limit, Elide elide, bool more)
{
    Par P;
    build(P, st, spans, ns, base, from, to, true);

    std::vector<int> text;
    int ell = -1;
    for (size_t i = 0; i < P.cl.size(); ++i)
    {
        if (P.cl[i].cp0 == P.n)
            ell = (int)i;
        else
            text.push_back((int)i);
    }
    float total = 0.0f;
    for (int i : text)
        total += P.cl[(size_t)i].w;
    // Cut at a line break with room for the ellipsis: the whole range and then
    // the ellipsis (lay_out() does the same for a line that is not complex).
    const bool tell = more && elide == Elide::Right && ell >= 0;
    if (ell < 0 || (total <= limit && !tell) || elide == Elide::None)
    {
        emit_line(out, P, text);
        return;
    }
    const float ew     = P.cl[(size_t)ell].w;
    if (tell && total + ew <= limit)
    {
        std::vector<int> all = text;
        all.push_back(ell);
        emit_line(out, P, all);
        return;
    }
    const float budget = limit - ew;
    std::vector<int> idx;
    if (elide == Elide::Right)
    {
        float w = 0.0f;
        size_t k = 0;
        while (k < text.size() && w + P.cl[(size_t)text[k]].w <= budget)
            w += P.cl[(size_t)text[k++]].w;
        idx.assign(text.begin(), text.begin() + (long)k);
        idx.push_back(ell);
    }
    else if (elide == Elide::Left)
    {
        float w = 0.0f;
        size_t k = text.size();
        while (k > 0 && w + P.cl[(size_t)text[k - 1]].w <= budget)
            w += P.cl[(size_t)text[--k]].w;
        idx.push_back(ell);
        idx.insert(idx.end(), text.begin() + (long)k, text.end());
    }
    else
    {
        float w = 0.0f;
        size_t k = 0;
        while (k < text.size() && w + P.cl[(size_t)text[k]].w <= budget * elide_head_share(elide))
            w += P.cl[(size_t)text[k++]].w;
        float t = 0.0f;
        size_t m = text.size();
        while (m > k && t + w + P.cl[(size_t)text[m - 1]].w <= budget)
            t += P.cl[(size_t)text[--m]].w;
        idx.assign(text.begin(), text.begin() + (long)k);
        idx.push_back(ell);
        idx.insert(idx.end(), text.begin() + (long)m, text.end());
    }
    emit_line(out, P, idx);
}

void draw_line(DrawList* dl, const Layout& lay, const Line& ln, const Span* spans, int ns, float x, float y,
               uint32_t col)
{
    for (uint32_t i = ln.g_from; i < ln.g_to; ++i)
    {
        const PlacedGlyph& g = lay.glyphs[i];
        if (g.blank || !g.face)
            continue;
        const uint32_t c = detail::colour_at(spans, ns, g.byte, col);
        // Down onto the line's one baseline (Line::base), from its own span's.
        const float down = ln.h > 0.0f ? ln.base - g.asc : 0.0f;
        detail::put_gid(dl, g.face, g.px, (int)g.gid, g.bold, g.slant, x + g.x, y + g.y + down, c);
    }
    // Rich text's underlines and strikeouts, cluster by cluster in the order
    // they are drawn, on the line's baseline.
    bool any = false;
    for (int k = 0; k < ns && !any; ++k)
        any = spans[k].deco != 0;
    if (!any)
        return;
    // emit_line() writes the clusters and their glyphs in one visual order, so
    // a cluster's glyphs come at or after the previous one's: one cursor that
    // only moves on. Each cluster's search from the line's start was
    // clusters x glyphs a line, every paint (review 2026-11-21d).
    uint32_t at = ln.g_from;
    for (uint32_t i = ln.c_from; i < ln.c_to; ++i)
    {
        const Cluster& cl = lay.clusters[i];
        const uint8_t  d  = detail::deco_at(spans, ns, cl.byte_from);
        if (!d || cl.byte_from == cl.byte_to)
            continue;
        // The face and size its glyphs were drawn in.
        const PlacedGlyph* g = nullptr;
        for (uint32_t k = at; k < ln.g_to; ++k)
            if (lay.glyphs[k].byte == cl.byte_from && lay.glyphs[k].face)
            {
                g  = &lay.glyphs[k];
                at = k;
                break;
            }
        if (!g)
            continue;
        const float base = y + (ln.h > 0.0f ? ln.base : g->asc);
        draw_decoration(dl, g->face, g->px, g->bold, d, x + cl.x0, x + cl.x1, base,
                        detail::colour_at(spans, ns, cl.byte_from, col));
    }
}

size_t hit_line(const Layout& lay, const Line& ln, float x)
{
    for (uint32_t i = ln.c_from; i < ln.c_to; ++i)
    {
        const Cluster& c = lay.clusters[i];
        if (x >= c.x0 && x < c.x1)
            return c.byte_from == c.byte_to ? kNoHit : (size_t)c.byte_from;
    }
    return kNoHit;
}

bool plain_line_rtl(const Style& st, const char* base, const Line& ln)
{
    if (!st.rtl_default)
        return false;
    const char* s = base + ln.from;
    const char* e = base + ln.to;
    while (s < e)
    {
        char32_t cp = 0;
        s += detail::utf8_next(s, e, &cp);
        const bidi::Class c = bidi::class_of(cp);
        if (c == bidi::L || c == bidi::R || c == bidi::AL)
            return c != bidi::L;
    }
    return true;
}

} // namespace cx
} // namespace font
} // namespace dil

#endif // DIL_TEXT_BIDI
