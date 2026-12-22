// qt2dil - Qt translations; see qt2dil_ts.h.
#include "qt2dil_ts.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <regex>
#include <set>

namespace qt2dil {

namespace {

std::string xml_unescape(const std::string& s)
{
    std::string o;
    for (size_t i = 0; i < s.size(); ++i)
    {
        if (s[i] != '&')
        {
            o += s[i];
            continue;
        }
        const size_t e = s.find(';', i);
        if (e == std::string::npos)
        {
            o += s[i];
            continue;
        }
        const std::string ent = s.substr(i + 1, e - i - 1);
        if (ent == "amp") o += '&';
        else if (ent == "lt") o += '<';
        else if (ent == "gt") o += '>';
        else if (ent == "quot") o += '"';
        else if (ent == "apos") o += '\'';
        else if (!ent.empty() && ent[0] == '#')
        {
            const long cp = ent.size() > 1 && (ent[1] == 'x' || ent[1] == 'X') ? std::strtol(ent.c_str() + 2, nullptr, 16)
                                                                                 : std::strtol(ent.c_str() + 1, nullptr, 10);
            // UTF-8
            if (cp < 0x80) o += (char)cp;
            else if (cp < 0x800) { o += (char)(0xC0 | (cp >> 6)); o += (char)(0x80 | (cp & 0x3F)); }
            else if (cp < 0x10000) { o += (char)(0xE0 | (cp >> 12)); o += (char)(0x80 | ((cp >> 6) & 0x3F)); o += (char)(0x80 | (cp & 0x3F)); }
            else { o += (char)(0xF0 | (cp >> 18)); o += (char)(0x80 | ((cp >> 12) & 0x3F)); o += (char)(0x80 | ((cp >> 6) & 0x3F)); o += (char)(0x80 | (cp & 0x3F)); }
        }
        else
        {
            o += s.substr(i, e - i + 1);
        }
        i = e;
    }
    return o;
}

// The next <tag ...>body</tag> (or <tag .../>) in `s` from `from`: its attributes, its body and where it ends.
// Scanned by hand: std::regex's [\s\S]*? recurses once per character with libstdc++, and a .ts context with a
// few thousand messages ran it out of stack (review 2026-11-06b).
bool next_element(const std::string& s, const std::string& tag, size_t from, std::string& attrs, std::string& body,
                  size_t& after, bool* self_closed = nullptr)
{
    const std::string open = "<" + tag, close = "</" + tag + ">";
    for (size_t at = s.find(open, from); at != std::string::npos; at = s.find(open, at + 1))
    {
        const size_t n = at + open.size();
        if (n >= s.size())
            return false;
        const char c = s[n];
        if (c != '>' && c != '/' && c != ' ' && c != '\t' && c != '\r' && c != '\n')
            continue;   // <messages>, not <message>
        const size_t gt = s.find('>', n);
        if (gt == std::string::npos)
            return false;
        attrs = s.substr(n, gt - n);
        if (!attrs.empty() && attrs.back() == '/')
        {
            attrs.pop_back();
            body.clear();
            after = gt + 1;
            if (self_closed)
                *self_closed = true;
            return true;
        }
        const size_t end = s.find(close, gt + 1);
        if (end == std::string::npos)
            return false;
        body  = s.substr(gt + 1, end - gt - 1);
        after = end + close.size();
        if (self_closed)
            *self_closed = false;
        return true;
    }
    return false;
}

std::string tag_text(const std::string& block, const std::string& tag)
{
    std::string attrs, body;
    size_t      after = 0;
    return next_element(block, tag, 0, attrs, body, after) ? xml_unescape(body) : std::string();
}

std::string po_escape(const std::string& s)
{
    std::string o;
    for (const char c : s)
    {
        if (c == '"' || c == '\\')
            o += '\\';
        if (c == '\n')
        {
            o += "\\n";
            continue;
        }
        if (c == '\t')
        {
            o += "\\t";
            continue;
        }
        if (c == '\r')
            continue;
        o += c;
    }
    return o;
}

std::string plural_expr(const std::string& lang, int n)
{
    if (n <= 1)
        return "0";
    const std::string l = lower(lang.substr(0, 2));
    if (n == 2)
        return (l == "fr" || l == "pt" || l == "hy" || l == "ff") ? "(n > 1)" : "(n != 1)";
    if (n == 3)
        return "(n%10==1 && n%100!=11 ? 0 : n%10>=2 && n%10<=4 && (n%100<10 || n%100>=20) ? 1 : 2)";
    return "(n != 1)";
}

} // namespace

bool parse_ts(const std::string& xml, std::string& language, std::vector<TsMessage>& out)
{
    // Only the <TS ...> tag's own attributes: no regex runs over the whole file.
    size_t ts_at = std::string::npos;
    for (size_t at = xml.find("<TS"); at != std::string::npos; at = xml.find("<TS", at + 1))
        if (at + 3 < xml.size() && (xml[at + 3] == '>' || std::isspace((unsigned char)xml[at + 3])))
        {
            ts_at = at;
            break;
        }
    if (ts_at == std::string::npos)
        return false;
    const size_t ts_gt = xml.find('>', ts_at);
    if (ts_gt == std::string::npos)
        return false;
    static const std::regex lang_re("language\\s*=\\s*\"([^\"]*)\"");
    std::smatch             lm;
    const std::string       attrs = xml.substr(ts_at + 3, ts_gt - ts_at - 3);
    if (std::regex_search(attrs, lm, lang_re))
        language = lm[1];

    std::string cattrs, ctx_block;
    for (size_t cpos = ts_gt + 1, cnext = 0; next_element(xml, "context", cpos, cattrs, ctx_block, cnext); cpos = cnext)
    {
        const std::string ctx_name = tag_text(ctx_block, "name");
        std::string       mattrs, body;
        for (size_t mpos = 0, mnext = 0; next_element(ctx_block, "message", mpos, mattrs, body, mnext); mpos = mnext)
        {
            TsMessage tm;
            tm.context = ctx_name;
            tm.numerus = mattrs.find("numerus=\"yes\"") != std::string::npos;
            tm.source  = tag_text(body, "source");
            tm.comment = tag_text(body, "comment");
            static const std::regex loc("<location\\s+([^>]*?)/?>");
            std::smatch             ll;
            if (std::regex_search(body, ll, loc))
            {
                static const std::regex fn("filename\\s*=\\s*\"([^\"]*)\"");
                static const std::regex ln("line\\s*=\\s*\"([^\"]*)\"");
                std::smatch             a, b;
                const std::string       la = ll[1];
                tm.location = (std::regex_search(la, a, fn) ? std::string(a[1]) : std::string()) +
                              (std::regex_search(la, b, ln) ? ":" + std::string(b[1]) : std::string());
            }
            std::string tattrs, tb;
            size_t      tnext = 0;
            if (next_element(body, "translation", 0, tattrs, tb, tnext))
            {
                tm.unfinished = tattrs.find("unfinished") != std::string::npos;
                tm.obsolete   = tattrs.find("vanished") != std::string::npos || tattrs.find("obsolete") != std::string::npos;
                if (tm.numerus)
                {
                    std::string nattrs, form;
                    for (size_t npos = 0, nnext = 0; next_element(tb, "numerusform", npos, nattrs, form, nnext);
                         npos = nnext)
                        tm.forms.push_back(xml_unescape(form));
                }
                else
                    tm.forms.push_back(xml_unescape(tb));
            }
            if (!tm.source.empty())
                out.push_back(tm);
        }
    }
    return true;
}

std::string write_po(const std::string& language, const std::vector<TsMessage>& messages, std::vector<std::string>& notes)
{
    // one entry per source text (and disambiguation); a source translated differently in two contexts keeps its
    // context (DIL's qsTr has the source text and the disambiguation only; qsTranslate(context, text) reaches the rest)
    struct Entry { std::string ctx, source, plural_source, comment; std::vector<std::string> forms; bool unfinished = false; };
    std::map<std::pair<std::string, std::string>, std::vector<const TsMessage*>> groups;   // (comment, source)
    for (const TsMessage& m : messages)
        if (!m.obsolete)
            groups[{ m.comment, m.source }].push_back(&m);

    int nplurals = 2;
    for (const TsMessage& m : messages)
        if (m.numerus && m.forms.size() > 0)
            nplurals = (int)m.forms.size();

    std::string o;
    o += "# Converted from a Qt .ts by qt2dil.\n";
    o += "msgid \"\"\nmsgstr \"\"\n\"Content-Type: text/plain; charset=UTF-8\\n\"\n";
    o += "\"Language: " + po_escape(language) + "\\n\"\n";
    o += "\"Plural-Forms: nplurals=" + std::to_string(nplurals) + "; plural=" + plural_expr(language, nplurals) + ";\\n\"\n\n";

    const auto emit = [&](const std::string& ctx, const TsMessage& m) {
        if (!m.location.empty())
            o += "#: " + m.location + "\n";
        if (m.unfinished)
            o += "#, fuzzy\n";
        if (!ctx.empty())
            o += "msgctxt \"" + po_escape(ctx) + "\"\n";
        o += "msgid \"" + po_escape(m.source) + "\"\n";
        if (m.numerus)
        {
            o += "msgid_plural \"" + po_escape(m.source) + "\"\n";
            for (int i = 0; i < nplurals; ++i)
                o += "msgstr[" + std::to_string(i) + "] \"" + po_escape((size_t)i < m.forms.size() && !m.unfinished ? m.forms[(size_t)i] : "") + "\"\n";
        }
        else
            o += "msgstr \"" + po_escape(m.forms.empty() || m.unfinished ? "" : m.forms[0]) + "\"\n";
        o += "\n";
    };

    for (const auto& g : groups)
    {
        const auto& v = g.second;
        bool same = true;
        for (const TsMessage* m : v)
            same = same && m->forms == v[0]->forms && m->unfinished == v[0]->unfinished;
        if (same)
            emit(g.first.first, *v[0]);   // the disambiguation, when there is one
        else
        {
            notes.push_back("'" + g.first.second + "' is translated differently in " + std::to_string(v.size()) +
                            " contexts: one .po entry per context (msgctxt); in the .dil use qsTranslate(context, text)");
            for (const TsMessage* m : v)
                emit(g.first.first.empty() ? m->context : g.first.first + "|" + m->context, *m);
        }
    }
    return o;
}

TsResult convert_ts(const Project& p, const Options& opt, Report& rep)
{
    TsResult res;
    // group the .ts by language
    std::map<std::string, std::vector<TsMessage>> by_lang;
    std::map<std::string, std::vector<std::string>> srcs;
    for (const std::string& f : p.ts_files)
    {
        std::string xml;
        if (!read_text(p.in_dir / f, xml))
            continue;
        std::string           lang;
        std::vector<TsMessage> msgs;
        if (!parse_ts(xml, lang, msgs))
        {
            rep.note("i18n", f, 0, "not a Qt .ts file");
            continue;
        }
        if (lang.empty())
        {
            // app_pt_BR.ts
            const std::string stem = fs::path(f).stem().string();
            const size_t      us   = stem.find('_');
            lang                   = us == std::string::npos ? stem : stem.substr(us + 1);
        }
        auto& dst = by_lang[lang];
        dst.insert(dst.end(), msgs.begin(), msgs.end());
        srcs[lang].push_back(f);
        FileRec& r = rep.file(f);
        r.kind     = "ts";
        r.dst      = "i18n/" + lang + ".po";
    }
    for (const auto& kv : by_lang)
    {
        std::vector<std::string> notes;
        const std::string        po = write_po(kv.first, kv.second, notes);
        const std::string        rel = "i18n/" + kv.first + ".po";
        write_text(opt.out_dir / rel, po);
        res.po_files.push_back(rel);
        res.languages.push_back(kv.first);
        for (const std::string& n : notes)
            rep.note("i18n", srcs[kv.first][0], 0, n);
        int unfinished = 0, total = 0;
        for (const TsMessage& m : kv.second)
        {
            ++total;
            unfinished += m.unfinished ? 1 : 0;
        }
        rep.note("i18n", srcs[kv.first][0], 0, std::to_string(total) + " messages -> " + rel + " (" + std::to_string(unfinished) + " unfinished)");
#ifdef QT2DIL_DILC_EXE
        {
            const fs::path exe = QT2DIL_DILC_EXE;
            std::error_code ec;
            if (fs::exists(exe, ec))
            {
                const fs::path out = opt.out_dir / "i18n";
#ifdef _WIN32
                // cmd.exe strips the first and last quote of a line that starts with one: the whole line quoted again.
                const std::string cmd = "\"\"" + exe.string() + "\" --compile-catalog \"" + (opt.out_dir / rel).string() + "\" -o \"" + out.string() + "\" 2>nul\"";
#else
                // sh: no outer quotes, and /dev/null -- `2>nul` made a file named nul (review 2026-11-06b).
                const std::string cmd = "\"" + exe.string() + "\" --compile-catalog \"" + (opt.out_dir / rel).string() + "\" -o \"" + out.string() + "\" 2>/dev/null";
#endif
                const int rc = std::system(cmd.c_str());
                const std::string cat = "i18n/" + kv.first + ".catalog.cpp";
                if (rc == 0 && fs::exists(opt.out_dir / cat, ec))
                    res.catalog_cpp.push_back(cat);
                else
                    rep.note("i18n", rel, 0, "dilc --compile-catalog did not run: run it by hand: dilc --compile-catalog " + rel + " -o i18n");
            }
        }
#endif
    }
    return res;
}

} // namespace qt2dil
