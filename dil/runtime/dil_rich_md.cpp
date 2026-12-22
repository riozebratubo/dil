// DIL - Markdown into the rich-text subset (dil_rich.h), for
// `textFormat: Text.MarkdownText`: what TextEdit.MarkdownText shows a
// news article or a guide as.
//
// Shared with dilc, which converts Markdown written as a literal at build time,
// so this file knows nothing of the rest of DIL. The subset it writes is the
// parser's own -- <b>, <i>, <font color size>, <br>, <a href> and entities --
// so what comes out is laid out by the Text as any other markup is.
//
// What it reads (a CommonMark-lite, the part articles are written in):
//   * ATX headings (# to ######), bold and a step larger: + 3, + 2, + 1 for the
//     first three levels, bigger than the body;
//   * paragraphs, their lines joined by a space; a line ending in two spaces or
//     a backslash breaks where it is; a blank line starts the next paragraph;
//   * bullet lists (-, *, +) and ordered ones (1.), nested by indentation;
//   * block quotes (>), in italics and indented;
//   * fenced code (``` or ~~~), kept line for line as it is written;
//   * a thematic break (---, ***, ___) as a line of box-drawing dashes;
//   * inline: **strong**, __strong__, *emphasis*, _emphasis_, `code`,
//     [links](url), <autolinks>, ![images](url) as their alt text, and
//     backslash escapes.
// Tables, footnotes, HTML blocks and the rest are shown as the text they are.
//
// Implemented here; declared in dil_rich.h.

#include "dil/runtime/dil_rich.h"

#include <ctype.h>
#include <string.h>

namespace dil {
namespace rich {
namespace {

bool is_space(char c) { return c == ' ' || c == '\t'; }

std::string escaped(const std::string& s)
{
    std::string out;
    out.reserve(s.size());
    for (char c : s)
    {
        if (c == '&')      out += "&amp;";
        else if (c == '<') out += "&lt;";
        else if (c == '>') out += "&gt;";
        else if (c == '"') out += "&quot;";
        else               out += c;
    }
    return out;
}

const char* kPunct = "\\`*_{}[]()#+-.!<>|~\"'";

// The inline half: one block's text in, markup out.
std::string inline_md(const std::string& s)
{
    std::string out;
    bool        strong = false, em = false;
    size_t      i = 0;
    const size_t n = s.size();
    constexpr size_t npos = std::string::npos;

    // A blank, for flanking: a space, a tab, or a hard break's mark.
    auto blank = [](char ch) { return is_space(ch) || ch == '\x01'; };

    auto open_close = [&](bool& flag, const char* tag) {
        out += flag ? std::string("</") + tag + ">" : std::string("<") + tag + ">";
        flag = !flag;
    };

    // The next `ch` at or after `from`, remembered: every search for one
    // character starts further on than the last (i only goes forward), so
    // the answer found last holds until the search passes it. Asked afresh
    // each time, a paragraph of `[` or `<` that never close scanned the rest
    // of the paragraph once for each -- quadratic, seconds for a few hundred
    // KB on the frame thread.
    struct Next
    {
        size_t from = 0, at = std::string::npos;
        bool   known = false;
    };
    Next next_rb, next_lb, next_rp, next_gt;
    auto next_of = [&](Next& m, char ch, size_t from) {
        if (!m.known || from < m.from || (m.at != std::string::npos && from > m.at))
        {
            m.at    = s.find(ch, from);
            m.known = true;
        }
        m.from = from;
        return m.at;
    };
    // The lengths of backtick runs nothing after a given place closes (a run
    // closes only on one of the same length, CommonMark 6.1): asked again for
    // one of those lengths, further on, the answer is the same.
    std::vector<size_t> unclosed_from;   // by run length; npos: not known to be unclosed
    auto closing_run = [&](size_t from, size_t ticks) -> size_t {
        if (ticks < unclosed_from.size() && unclosed_from[ticks] != std::string::npos && from >= unclosed_from[ticks])
            return std::string::npos;
        for (size_t j = from; j < n;)
        {
            if (s[j] != '`')
            {
                ++j;
                continue;
            }
            size_t run = 0;
            while (j + run < n && s[j + run] == '`')
                ++run;
            if (run == ticks)
                return j;
            j += run;
        }
        if (unclosed_from.size() <= ticks)
            unclosed_from.resize(ticks + 1, std::string::npos);
        unclosed_from[ticks] = from;
        return std::string::npos;
    };

    // A link's address, CommonMark's way: parentheses inside it in balanced
    // pairs, a backslash escaping the next character, ended by the ')' that
    // closes the link or by the blank before a title (review 2026-11-21c:
    // "[x](.../Foo_(bar))" was cut at the first ')'). Three tables, made the
    // first time a link is tried, keep every try a walk of the few places
    // that matter rather than of the rest of the paragraph: the next of
    // ( ) \ or a blank, the next blank, and each '(' its partner.
    constexpr uint32_t    kNone = 0xFFFFFFFFu;
    std::vector<uint32_t> next_special, next_blank, partner;
    bool                  tables = false;
    auto build_tables = [&]() {
        tables = true;
        next_special.assign(n + 1, (uint32_t)n);
        next_blank.assign(n + 1, (uint32_t)n);
        for (size_t j = n; j-- > 0;)
        {
            const char ch   = s[j];
            next_special[j] = (ch == '(' || ch == ')' || ch == '\\' || blank(ch)) ? (uint32_t)j : next_special[j + 1];
            next_blank[j]   = blank(ch) ? (uint32_t)j : next_blank[j + 1];
        }
        partner.assign(n, kNone);
        std::vector<uint32_t> open;
        for (size_t j = 0; j < n; ++j)
        {
            if (s[j] == '\\')
                ++j;
            else if (s[j] == '(')
                open.push_back((uint32_t)j);
            else if (s[j] == ')' && !open.empty())
            {
                partner[open.back()] = (uint32_t)j;
                open.pop_back();
            }
        }
    };
    // Where the address from `p` ends -- at its ')' or a blank -- or npos.
    auto address_end = [&](size_t p) -> size_t {
        if (n >= kNone)
            return npos;
        if (!tables)
            build_tables();
        while (p < n)
        {
            p = next_special[p];
            if (p >= n)
                return npos;
            const char ch = s[p];
            if (ch == '\\')
            {
                p += 2;
                continue;
            }
            if (ch == '(')
            {
                const uint32_t m = partner[p];
                if (m == kNone || next_blank[p] < m)
                    return npos;   // unbalanced, or a blank inside: not an address
                p = (size_t)m + 1;
                continue;
            }
            return p;
        }
        return npos;
    };

    // The next closing `mark` at or after `from`: one with no blank before
    // it. Remembered as next_of() remembers, for the same reason.
    struct Closer
    {
        size_t from = 0, at = std::string::npos;
        bool   known = false;
    };
    Closer closers[4];   // *, **, _, __
    auto closer_after = [&](Closer& m, const std::string& mark, size_t from) {
        if (!m.known || from < m.from || (m.at != npos && from > m.at))
        {
            size_t q = s.find(mark, from);
            while (q != npos && blank(s[q - 1]))
                q = s.find(mark, q + 1);
            m.at    = q;
            m.known = true;
        }
        m.from = from;
        return m.at;
    };

    while (i < n)
    {
        const char c = s[i];

        // A backslash takes the punctuation after it literally.
        if (c == '\\' && i + 1 < n && strchr(kPunct, s[i + 1]))
        {
            out += escaped(std::string(1, s[i + 1]));
            i += 2;
            continue;
        }

        // `code`: literal up to a run of as many backticks -- the first ticks
        // of a longer run are no closer -- and a run nothing closes is
        // literal, the whole of it (it was split, and its second tick opened
        // a span of its own).
        if (c == '`')
        {
            size_t ticks = 0;
            while (i + ticks < n && s[i + ticks] == '`')
                ++ticks;
            const size_t end = closing_run(i + ticks, ticks);
            if (end != std::string::npos)
            {
                std::string code = s.substr(i + ticks, end - i - ticks);
                if (code.size() >= 2 && code.front() == ' ' && code.back() == ' ')
                    code = code.substr(1, code.size() - 2);
                out += escaped(code);
                i = end + ticks;
                continue;
            }
            out.append(ticks, '`');
            i += ticks;
            continue;
        }

        // ![alt](url): the alt text. [text](url): a link. The `[` nearest the
        // `]` opens it: in `[ [a](u)` the link is `[a](u)`, the first `[` is
        // text (its label held a `[`, and was " [a").
        const bool image = c == '!' && i + 1 < n && s[i + 1] == '[';
        if (c == '[' || image)
        {
            const size_t open  = image ? i + 1 : i;
            const size_t close = next_of(next_rb, ']', open + 1);
            const size_t inner = close != std::string::npos ? next_of(next_lb, '[', open + 1) : std::string::npos;
            if (close != std::string::npos && inner > close && close + 1 < n && s[close + 1] == '(' &&
                next_of(next_rp, ')', close + 2) != std::string::npos)
            {
                size_t from = close + 2;
                while (from < n && blank(s[from]))
                    ++from;
                const size_t end = address_end(from);
                // A title after the address ("...") is not shown: the link
                // ends at the next ')'.
                const size_t paren =
                    end == npos ? npos : s[end] == ')' ? end : next_of(next_rp, ')', end);
                if (paren != std::string::npos)
                {
                    const std::string label = s.substr(open + 1, close - open - 1);
                    std::string       url;
                    for (size_t k = from; k < end; ++k)
                    {
                        if (s[k] == '\\' && k + 1 < end && strchr(kPunct, s[k + 1]))
                            ++k;
                        url += s[k];
                    }
                    if (image)
                        out += inline_md(label);
                    else
                        out += "<a href=\"" + escaped(url) + "\">" + inline_md(label) + "</a>";
                    i = paren + 1;
                    continue;
                }
            }
        }

        // <https://...>: an autolink.
        if (c == '<')
        {
            const size_t close = next_of(next_gt, '>', i + 1);
            if (close != std::string::npos)
            {
                const std::string inner = s.substr(i + 1, close - i - 1);
                if (inner.find("://") != std::string::npos && inner.find(' ') == std::string::npos)
                {
                    out += "<a href=\"" + escaped(inner) + "\">" + escaped(inner) + "</a>";
                    i = close + 1;
                    continue;
                }
            }
        }

        // ** / __ strong, * / _ emphasis. An underscore inside a word is just
        // an underscore, as CommonMark has it (snake_case stays itself).
        if (c == '*' || c == '_')
        {
            const bool dbl = i + 1 < n && s[i + 1] == c;
            if (c == '_')
            {
                const bool before = i > 0 && isalnum((unsigned char)s[i - 1]);
                const size_t after_at = i + (dbl ? 2 : 1);
                const bool after = after_at < n && isalnum((unsigned char)s[after_at]);
                if (before && after)
                {
                    out += dbl ? "__" : "_";
                    i += dbl ? 2 : 1;
                    continue;
                }
            }
            // CommonMark's flanking: a marker opens only with no blank after
            // it, and with a closer -- one with no blank before it -- ahead;
            // it closes only with no blank before it (review 2026-11-21c:
            // "2 * 3 * 4" put " 3 " in italics). Anything else is the
            // character itself.
            const std::string mark(dbl ? 2 : 1, c);
            const size_t      mlen         = mark.size();
            const bool        open_now     = dbl ? strong : em;
            const bool        blank_before = i == 0 || blank(s[i - 1]);
            const bool        blank_after  = i + mlen >= n || blank(s[i + mlen]);
            const bool        acts =
                open_now ? !blank_before
                         : !blank_after && closer_after(closers[(c == '_' ? 2 : 0) + (dbl ? 1 : 0)], mark,
                                                        i + mlen) != npos;
            if (acts)
            {
                if (dbl)
                    open_close(strong, "b");
                else
                    open_close(em, "i");
                i += mark.size();
                continue;
            }
        }

        out += escaped(std::string(1, c));
        ++i;
    }
    if (em)
        out += "</i>";
    if (strong)
        out += "</b>";
    return out;
}

// Leading spaces, a tab counting as four.
size_t indent_of(const std::string& line, size_t& at)
{
    size_t cols = 0;
    at          = 0;
    while (at < line.size() && is_space(line[at]))
    {
        cols += line[at] == '\t' ? 4 : 1;
        ++at;
    }
    return cols;
}

bool is_rule(const std::string& t)
{
    char   mark  = 0;
    size_t count = 0;
    for (char c : t)
    {
        if (is_space(c))
            continue;
        if (c != '-' && c != '*' && c != '_')
            return false;
        if (mark && c != mark)
            return false;
        mark = c;
        ++count;
    }
    return count >= 3;
}

} // namespace

std::string markdown_to_markup(const char* begin, const char* end)
{
    std::string out;
    if (!begin || begin >= end)
        return out;

    std::vector<std::string> lines;
    {
        const char* s = begin;
        while (s <= end)
        {
            const char* nl = s;
            while (nl < end && *nl != '\n')
                ++nl;
            std::string line(s, nl);
            if (!line.empty() && line.back() == '\r')
                line.pop_back();
            lines.push_back(line);
            if (nl >= end)
                break;
            s = nl + 1;
        }
    }

    std::string para;          // the paragraph being gathered, raw
    bool        blocks = false; // something was written already
    bool        fenced     = false;
    bool        code_first = false;
    char        fence_ch   = 0;   // ` or ~
    size_t      fence_len  = 0;   // its run: a closing fence is at least as long

    auto separate = [&](bool blank_line) {
        if (blocks)
            out += blank_line ? "\n\n" : "\n";
        blocks = true;
    };
    auto flush_para = [&]() {
        // A hard break on the paragraph's last line breaks nothing (CommonMark):
        // it was a <br> before the blank line, a line too many.
        while (!para.empty() && (para.back() == '\x01' || is_space(para.back())))
            para.pop_back();
        if (para.empty())
            return;
        separate(true);
        out += inline_md(para);
        para.clear();
    };

    bool in_list = false;
    for (const std::string& raw : lines)
    {
        size_t       at     = 0;
        const size_t indent = indent_of(raw, at);
        const std::string t = raw.substr(at);

        // A fence's run of ` or ~ (review 2026-11-21c: a ```` block closed at
        // the first ``` inside it, and at a "```python" line).
        size_t run = 0;
        if (!t.empty() && (t[0] == '`' || t[0] == '~'))
            while (run < t.size() && t[run] == t[0])
                ++run;
        if (fenced)
        {
            // Closed by a run of the same character, no shorter, and nothing after it.
            size_t rest = run;
            while (rest < t.size() && is_space(t[rest]))
                ++rest;
            if (run > 0 && t[0] == fence_ch && run >= fence_len && rest == t.size())
            {
                fenced = false;
                continue;
            }
            if (!code_first)
                out += "\n";
            out += escaped(raw);
            code_first = false;
            continue;
        }
        // Opened by three or more; a backtick fence's info string has no backtick.
        if (run >= 3 && (t[0] == '~' || t.find('`', run) == std::string::npos))
        {
            flush_para();
            separate(true);
            fenced     = true;
            code_first = true;
            fence_ch   = t[0];
            fence_len  = run;
            in_list    = false;
            continue;
        }

        if (t.empty())
        {
            flush_para();
            in_list = false;
            continue;
        }

        // A heading.
        if (t[0] == '#')
        {
            size_t level = 0;
            while (level < t.size() && t[level] == '#')
                ++level;
            if (level <= 6 && (level == t.size() || is_space(t[level])))
            {
                flush_para();
                std::string title = t.substr(level);
                // A closing run of '#' only after a blank (or as the whole
                // title): "# C#" is about C#, not C (review 2026-11-21c).
                while (!title.empty() && is_space(title.back()))
                    title.pop_back();
                size_t hashes = title.size();
                while (hashes > 0 && title[hashes - 1] == '#')
                    --hashes;
                if (hashes < title.size() && (hashes == 0 || is_space(title[hashes - 1])))
                    title.resize(hashes);
                while (!title.empty() && is_space(title.back()))
                    title.pop_back();
                size_t lead = 0;
                while (lead < title.size() && is_space(title[lead]))
                    ++lead;
                title = title.substr(lead);
                separate(true);
                const char* size = level == 1 ? "+3" : level == 2 ? "+2" : level == 3 ? "+1" : nullptr;
                out += "<b>";
                if (size)
                    out += std::string("<font size=\"") + size + "\">";
                out += inline_md(title);
                if (size)
                    out += "</font>";
                out += "</b>";
                in_list = false;
                continue;
            }
        }

        if (is_rule(t) && para.empty())
        {
            separate(true);
            out += "\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2"
                   "\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80";
            in_list = false;
            continue;
        }

        // A block quote.
        if (t[0] == '>')
        {
            flush_para();
            separate(false);
            std::string q = t.substr(1);
            if (!q.empty() && is_space(q[0]))
                q = q.substr(1);
            out += "    <i>" + inline_md(q) + "</i>";
            in_list = false;
            continue;
        }

        // A list item: a bullet, or a number and a dot.
        std::string marker;
        size_t      body_at = 0;
        if ((t[0] == '-' || t[0] == '*' || t[0] == '+') && t.size() > 1 && is_space(t[1]))
        {
            marker  = "\xe2\x80\xa2";   // a bullet
            body_at = 2;
        }
        else
        {
            size_t d = 0;
            while (d < t.size() && t[d] >= '0' && t[d] <= '9')
                ++d;
            if (d > 0 && d < t.size() && (t[d] == '.' || t[d] == ')') && d + 1 < t.size() &&
                is_space(t[d + 1]))
            {
                marker  = t.substr(0, d) + ".";
                body_at = d + 2;
            }
        }
        if (!marker.empty())
        {
            flush_para();
            separate(!in_list);
            in_list = true;
            out += std::string(2 + (indent / 2) * 2, ' ') + marker + " " + inline_md(t.substr(body_at));
            continue;
        }

        // A continuation of a list item: indented under it, or a lazy one
        // straight after it (CommonMark's lazy continuation line; review
        // 2026-11-21c: it started a paragraph of its own).
        if (in_list && para.empty())
        {
            out += " " + inline_md(t);
            continue;
        }

        // Paragraph text. Two trailing spaces or a backslash break the line.
        const bool hard = raw.size() >= 2 && ((raw.back() == ' ' && raw[raw.size() - 2] == ' ') || raw.back() == '\\');
        std::string piece = t;
        while (!piece.empty() && (is_space(piece.back()) || (hard && piece.back() == '\\')))
            piece.pop_back();
        if (!para.empty() && para.back() != '\n')
            para += ' ';
        para += piece;
        in_list = false;
        if (hard)
            para += "\x01";   // a line break, turned into <br> once the inline pass is done
    }
    flush_para();

    // The hard breaks marked above.
    std::string done;
    done.reserve(out.size());
    for (size_t i = 0; i < out.size(); ++i)
    {
        if (out[i] == '\x01')
        {
            done += "<br>";
            if (i + 1 < out.size() && out[i + 1] == ' ')
                ++i;
            continue;
        }
        done += out[i];
    }
    return done;
}

} // namespace rich
} // namespace dil
