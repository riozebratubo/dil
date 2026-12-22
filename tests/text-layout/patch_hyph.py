"""One-off patch (kept per the intermediary-artifacts policy): hyphenation in
dil/render/dil_font.{h,cpp}, Text.hyphenation in dil/runtime/dil.{h,cpp}."""
import os

ROOT = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", ".."))


def load(p):
    s = open(os.path.join(ROOT, p), encoding="utf-8", newline="").read()
    return s.replace("\r\n", "\n"), "\r\n" in s


def save(p, s, crlf):
    open(os.path.join(ROOT, p), "w", encoding="utf-8", newline="").write(s.replace("\n", "\r\n") if crlf else s)


def patch(path, edits):
    s, crlf = load(path)
    for old, new in edits:
        assert old in s, (path, old[:80])
        s = s.replace(old, new, 1)
    save(path, s, crlf)


patch("dil/render/dil_font.h", [
    ('''    uint8_t     dir         = 0;
    bool        rtl_default = false;
    const char* lang        = nullptr;
};''', '''    uint8_t     dir         = 0;
    bool        rtl_default = false;
    const char* lang        = nullptr;

    // Hyphenation (HYPHENATION, dil/cmake/dil_text.cmake): break words with a
    // hyphen where the language's patterns allow (`hyph_lang`, null: `lang`);
    // soft hyphens are honoured whatever this says.
    bool        hyphenate   = false;
    const char* hyph_lang   = nullptr;
};'''),
    ('''    uint32_t c_from = 0, c_to = 0;
    bool     rtl    = false;     // the paragraph's direction
    bool     cx     = false;     // laid out by the complex path
};''', '''    uint32_t c_from = 0, c_to = 0;
    bool     rtl    = false;     // the paragraph's direction
    bool     cx     = false;     // laid out by the complex path

    // The line ends in a hyphen the text does not have: a word was broken across
    // two lines. Drawn after the last character and counted in `width`.
    bool     hyphen = false;
};'''),
])

patch("dil/render/dil_font.cpp", [
    ('#include "dil/render/dil_textcolor.h"\n', '#include "dil/render/dil_textcolor.h"\n#include "dil/render/dil_hyphen.h"\n'),
    # soft hyphen: no width
    ('''inline float glyph_advance(const Resolved& r, char32_t cp)
{
    return advance(r.face, cp, r.px) + (r.bold ? embolden_by(r.px, r.bold) : 0.0f);
}''', '''inline float glyph_advance(const Resolved& r, char32_t cp)
{
#ifdef DIL_TEXT_HYPHEN
    if (cp == 0xAD)
        return 0.0f;          // a soft hyphen takes room only where a line breaks at it
#endif
    return advance(r.face, cp, r.px) + (r.bold ? embolden_by(r.px, r.bold) : 0.0f);
}'''),
    ('''        if (cp != U'\\n' && cp != U'\\r')
            x = put(dl, r, size_bucket(r.px), cp, x, y, c);
        s += used;''', '''        if (cp != U'\\n' && cp != U'\\r'
#ifdef DIL_TEXT_HYPHEN
            && cp != 0xAD
#endif
        )
            x = put(dl, r, size_bucket(r.px), cp, x, y, c);
        s += used;'''),
])

HYPH_FN = '''
#ifdef DIL_TEXT_HYPHEN
inline bool is_word_blank(char c) { return c == ' ' || c == '\\t'; }

// wrap_word() has chosen where the line ends, `eol`. If the word that goes over
// the edge -- the one eol is inside, or the next after the blanks -- has a place
// to break it, with a hyphen, that leaves more of the line used, this moves eol
// there and says so. A soft hyphen in the word is the only break point it has;
// otherwise the language's patterns say.
const char* try_hyphenate(const Style& st, const Span* spans, int n, const char* base, const char* p,
                          const char* eol, const char* end, float wrap_w, const hyph::Patterns* pat,
                          bool& hyphen)
{
    hyphen = false;
    if (eol >= end)
        return eol;

    // The word.
    const char* ws = eol;
    const char* we;
    if (eol > p && !is_word_blank(eol[-1]) && !is_word_blank(*eol))
    {
        while (ws > p && !is_word_blank(ws[-1]))
            --ws;
    }
    else
    {
        while (ws < end && is_word_blank(*ws))
            ++ws;
    }
    we = ws;
    while (we < end && !is_word_blank(*we))
        ++we;
    if (ws >= we)
        return eol;

    std::vector<char32_t> cps;
    std::vector<const char*> at;
    bool has_soft = false;
    for (const char* s = ws; s < we;)
    {
        char32_t cp = 0;
        const int used = utf8_next(s, we, &cp);
        cps.push_back(cp);
        at.push_back(s);
        has_soft |= cp == 0xAD;
        s += used;
    }
    at.push_back(we);

    // Candidate break points, as the byte offset a line would end at.
    std::vector<const char*> cand;
    if (has_soft)
    {
        for (size_t i = 0; i < cps.size(); ++i)
            if (cps[i] == 0xAD && i > 0 && i + 1 < cps.size())
                cand.push_back(at[i + 1]);
    }
    else if (pat)
    {
        // The letters only: what is round them (a bracket, a comma) is not hyphenated.
        size_t a = 0, b = cps.size();
        auto letter = [](char32_t c) { return c >= 0x80 || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z'); };
        while (a < b && !letter(cps[a]))
            ++a;
        while (b > a && !letter(cps[b - 1]))
            --b;
        if (b - a >= 4)
        {
            std::vector<uint8_t> allowed(b - a + 1);
            hyph::hyphenate(*pat, cps.data() + a, b - a, allowed.data());
            for (size_t i = 1; i + 1 <= b - a - 1 + 1 && i < b - a; ++i)
                if (allowed[i])
                    cand.push_back(at[a + i]);
        }
    }
    if (cand.empty())
        return eol;

    // The longest piece that fits with its hyphen.
    for (size_t k = cand.size(); k-- > 0;)
    {
        const char* c = cand[k];
        if (c <= p)
            continue;
        const Resolved r = resolve(st, spans, n, (size_t)(c - 1 - base));
        const float hw = glyph_advance(r, U'-');
        if (measure_range(st, spans, n, base, p, c) + hw <= wrap_w)
        {
            hyphen = true;
            return c;
        }
    }
    return eol;
}
#endif
'''
EDITS = [
    ('''// Where a line has to break: at blanks,
// after punctuation, and mid-word only when one word cannot fit at all.''', HYPH_FN + '''
// Where a line has to break: at blanks,
// after punctuation, and mid-word only when one word cannot fit at all.'''),
    # lay_out: use it
    ('''            const char* eol = para_end;
            if (breaking)
            {
                if (wrap == Wrap::Anywhere)
                    eol = wrap_any(st, spans, span_count, begin, p, para_end, wrap_w);
                else
                    eol = wrap_word(st, spans, span_count, begin, p, para_end, wrap_w,
                                    wrap == Wrap::WordOrAny);
            }

            Line ln;
            ln.from  = (size_t)(p - begin);
            ln.to    = (size_t)(eol - begin);
            ln.width = measure_range(st, spans, span_count, begin, p, eol);
            out.lines.push_back(ln);''', '''            const char* eol = para_end;
            bool        hyphen = false;
            if (breaking)
            {
                if (wrap == Wrap::Anywhere)
                    eol = wrap_any(st, spans, span_count, begin, p, para_end, wrap_w);
                else
                {
                    eol = wrap_word(st, spans, span_count, begin, p, para_end, wrap_w,
                                    wrap == Wrap::WordOrAny);
#ifdef DIL_TEXT_HYPHEN
                    eol = try_hyphenate(st, spans, span_count, begin, p, eol, para_end, wrap_w, pattern,
                                        hyphen);
#endif
                }
            }

            Line ln;
            ln.from  = (size_t)(p - begin);
            ln.to    = (size_t)(eol - begin);
            ln.width = measure_range(st, spans, span_count, begin, p, eol);
#ifdef DIL_TEXT_HYPHEN
            if (hyphen)
            {
                ln.hyphen = true;
                ln.width += glyph_advance(resolve(st, spans, span_count, ln.to - 1), U'-');
            }
#endif
            out.lines.push_back(ln);'''),
    ('''    const float lh = st.line_height > 0.0f ? st.line_height : line_height(st.face, st.px);
    const bool  breaking = wrap != Wrap::None && wrap_w > 0.0f;
''', '''    const float lh = st.line_height > 0.0f ? st.line_height : line_height(st.face, st.px);
    const bool  breaking = wrap != Wrap::None && wrap_w > 0.0f;
#ifdef DIL_TEXT_HYPHEN
    // The patterns of the language, when the text asked for hyphenation; soft hyphens work without.
    const hyph::Patterns* pattern =
        st.hyphenate ? hyph::find(st.hyph_lang && *st.hyph_lang ? st.hyph_lang : st.lang) : nullptr;
#endif
'''),
    ('''            out.lines.back().to    = (size_t)(end - begin);
            out.lines.back().width = measure_range(st, spans, span_count, begin,
                                                   begin + out.lines.back().from, end);''', '''            out.lines.back().to     = (size_t)(end - begin);
            out.lines.back().hyphen = false;
            out.lines.back().width  = measure_range(st, spans, span_count, begin,
                                                    begin + out.lines.back().from, end);'''),
    ('''        else if (ln.width > wrap_w)
        {
            const char*    from = begin + ln.from;''', '''        else if (ln.width > wrap_w)
        {
            ln.hyphen = false;
            const char*    from = begin + ln.from;'''),
    # draw the hyphen
    ('''        else if (ln.ellipsis == 3)
        {
            x = put(dl, r, size_bucket(r.px), kEllipsis, x, y, ec);
        }
    }
}''', '''        else if (ln.ellipsis == 3)
        {
            x = put(dl, r, size_bucket(r.px), kEllipsis, x, y, ec);
        }
        if (ln.hyphen && ln.to > ln.from)
            put(dl, resolve(st_, spans, span_count, ln.to - 1), size_bucket(resolve(st_, spans, span_count, ln.to - 1).px),
                U'-', x, y, ec);
    }
}'''),
]
patch("dil/render/dil_font.cpp", EDITS)

patch("dil/runtime/dil.h", [
    ('''    int maximum_line_count = 0;''', '''    int maximum_line_count = 0;

    // Break words with a hyphen where the language's patterns say (HYPHENATION in
    // the app's build, dil/render/dil_hyphen.h); `hyphenation_language` names one
    // ("de"), else the active language. Soft hyphens work without either.
    bool        hyphenation = false;
    std::string hyphenation_language;'''),
])
patch("dil/runtime/dil.cpp", [
    ('''        l.st.line_height == s.line_height && l.st.dir == s.dir && l.st.rtl_default == s.rtl_default &&''',
     '''        l.st.line_height == s.line_height && l.st.dir == s.dir && l.st.rtl_default == s.rtl_default &&
        l.st.hyphenate == s.hyphenate && l.hyph_lang == hyphenation_language &&'''),
    ('''    l.lang_ver  = i18n::version();
    l.valid     = true;''', '''    l.lang_ver  = i18n::version();
    l.hyph_lang = hyphenation_language;
    l.valid     = true;'''),
    ('''    s.rtl_default = mirrored();
    s.lang        = i18n::current_language();''', '''    s.rtl_default = mirrored();
    s.lang        = i18n::current_language();
    s.hyphenate   = hyphenation;
    s.hyph_lang   = hyphenation_language.c_str();'''),
])
patch("dil/runtime/dil.h", [
    ('''        uint32_t     lang_ver  = 0;      // i18n::version() it was made in''', '''        uint32_t     lang_ver  = 0;      // i18n::version() it was made in
        std::string  hyph_lang;'''),
])
patch("dil/compiler/dil_sema.cpp", [
    ('''    { "maximumLineCount", TypeKind::Int,    false, true, Sink::Field,        "maximum_line_count" },
    { "lineHeight",       TypeKind::Real,   false, true, Sink::Field,        "line_height"        },''', '''    { "maximumLineCount", TypeKind::Int,    false, true, Sink::Field,        "maximum_line_count" },
    { "hyphenation",         TypeKind::Bool,   false, true, Sink::Field,     "hyphenation"          },
    { "hyphenationLanguage", TypeKind::String, false, true, Sink::Field,     "hyphenation_language" },
    { "lineHeight",       TypeKind::Real,   false, true, Sink::Field,        "line_height"        },'''),
])
print("patched")
