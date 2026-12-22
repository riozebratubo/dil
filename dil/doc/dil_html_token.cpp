// DIL - the HTML tokenizer: HTML standard 13.2.5. The states are written as
// functions that run to the end of a token rather than as one state per case,
// so names here are of constructs; what each does with every character, and at
// the end of the input, is the standard's.
#include "dil/doc/dil_html_token.h"

#include <string.h>

namespace dil {
namespace doc {
namespace html {

namespace {

#include "dil/doc/dil_html_entities.inc"

bool is_space(int c) { return c == ' ' || c == '\t' || c == '\n' || c == '\f' || c == '\r'; }
bool is_alpha(int c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
bool is_digit(int c) { return c >= '0' && c <= '9'; }
bool is_alnum(int c) { return is_alpha(c) || is_digit(c); }
char lower(int c) { return (char)(c >= 'A' && c <= 'Z' ? c + 32 : c); }

int hex_value(int c)
{
    if (is_digit(c))
        return c - '0';
    c = lower(c);
    return c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
}

void append_byte(std::string& out, int c)
{
    if (c == 0)
        out += "\xEF\xBF\xBD";
    else
        out += (char)c;
}

const Entity* find_entity(std::string_view name)
{
    size_t lo = 0, hi = sizeof kEntities / sizeof kEntities[0];
    while (lo < hi)
    {
        const size_t mid = (lo + hi) / 2;
        const int    cmp = std::string_view(kEntityNames + kEntities[mid].at, kEntities[mid].len).compare(name);
        if (cmp == 0)
            return &kEntities[mid];
        if (cmp < 0)
            lo = mid + 1;
        else
            hi = mid;
    }
    return nullptr;
}

} // namespace

void append_utf8(std::string& out, uint32_t c)
{
    if (c < 0x80)
        out += (char)c;
    else if (c < 0x800)
    {
        out += (char)(0xC0 | (c >> 6));
        out += (char)(0x80 | (c & 0x3F));
    }
    else if (c < 0x10000)
    {
        out += (char)(0xE0 | (c >> 12));
        out += (char)(0x80 | ((c >> 6) & 0x3F));
        out += (char)(0x80 | (c & 0x3F));
    }
    else
    {
        out += (char)(0xF0 | (c >> 18));
        out += (char)(0x80 | ((c >> 12) & 0x3F));
        out += (char)(0x80 | ((c >> 6) & 0x3F));
        out += (char)(0x80 | (c & 0x3F));
    }
}

std::string preprocess(const char* begin, const char* end)
{
    std::string out;
    out.reserve((size_t)(end - begin));
    const unsigned char* p = (const unsigned char*)begin;
    const unsigned char* e = (const unsigned char*)end;
    if (e - p >= 3 && p[0] == 0xEF && p[1] == 0xBB && p[2] == 0xBF)
        p += 3;
    while (p < e)
    {
        const unsigned c = *p;
        if (c < 0x80)
        {
            if (c == '\r')
            {
                out += '\n';
                p += (p + 1 < e && p[1] == '\n') ? 2 : 1;
                continue;
            }
            out += (char)c;
            ++p;
            continue;
        }
        // One well-formed sequence, or one U+FFFD for its longest valid prefix.
        int      need = 0;
        unsigned lo = 0x80, hi = 0xBF;
        if (c >= 0xC2 && c <= 0xDF)
            need = 1;
        else if (c >= 0xE0 && c <= 0xEF)
        {
            need = 2;
            if (c == 0xE0) lo = 0xA0;
            if (c == 0xED) hi = 0x9F;
        }
        else if (c >= 0xF0 && c <= 0xF4)
        {
            need = 3;
            if (c == 0xF0) lo = 0x90;
            if (c == 0xF4) hi = 0x8F;
        }
        int got = 0;
        while (got < need && p + 1 + got < e && p[1 + got] >= lo && p[1 + got] <= hi)
        {
            ++got;
            lo = 0x80;
            hi = 0xBF;
        }
        if (need && got == need)
            out.append((const char*)p, (size_t)need + 1);
        else
            out += "\xEF\xBF\xBD";
        p += 1 + got;
    }
    return out;
}

void Tokenizer::char_ref(std::string& out, bool in_attribute)
{
    // pos_ is at '&'.
    ++pos_;
    if (peek() == '#')
    {
        const bool hex = peek(1) == 'x' || peek(1) == 'X';
        size_t     at = pos_ + (hex ? 2 : 1);
        uint32_t   code = 0;
        size_t     digits = 0;
        for (; at < in_.size(); ++at, ++digits)
        {
            const int c = (unsigned char)in_[at];
            const int v = hex ? hex_value(c) : is_digit(c) ? c - '0' : -1;
            if (v < 0)
                break;
            if (code <= 0x10FFFF)
                code = code * (hex ? 16u : 10u) + (uint32_t)v;
        }
        if (!digits)
        {
            out += '&';
            return;
        }
        if (at < in_.size() && in_[at] == ';')
            ++at;
        pos_ = at;
        // The C1 range is read as Windows-1252.
        static const uint16_t kC1[32] = {
            0x20AC, 0x81,   0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021,
            0x02C6, 0x2030, 0x0160, 0x2039, 0x0152, 0x8D,   0x017D, 0x8F,
            0x90,   0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014,
            0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0x9D,   0x017E, 0x0178,
        };
        if (code == 0 || code > 0x10FFFF || (code >= 0xD800 && code <= 0xDFFF))
            code = 0xFFFD;
        else if (code >= 0x80 && code <= 0x9F)
            code = kC1[code - 0x80];
        append_utf8(out, code);
        return;
    }

    size_t n = 0;
    while (n < 32 && is_alnum(peek(n)))
        ++n;
    const Entity* found = nullptr;
    size_t        used = 0;
    if (n && peek(n) == ';')
    {
        found = find_entity(in_.substr(pos_, n + 1));
        used = n + 1;
    }
    // The names that may lack their semicolon.
    for (size_t len = n; !found && len >= 2; --len)
    {
        found = find_entity(in_.substr(pos_, len));
        used = len;
    }
    if (!found)
    {
        out += '&';
        return;
    }
    if (in_attribute && kEntityNames[found->at + found->len - 1] != ';' &&
        (peek(used) == '=' || is_alnum(peek(used))))
    {
        out += '&';
        return;
    }
    pos_ += used;
    append_utf8(out, found->first);
    if (found->second)
        append_utf8(out, found->second);
}

bool Tokenizer::at_end_tag() const
{
    if (peek() != '<' || peek(1) != '/' || last_start_.empty())
        return false;
    for (size_t i = 0; i < last_start_.size(); ++i)
        if (peek(2 + i) < 0 || lower(peek(2 + i)) != last_start_[i])
            return false;
    const int after = peek(2 + last_start_.size());
    return is_space(after) || after == '/' || after == '>';
}

void Tokenizer::next(Token& out)
{
    for (;;)
    {
        out.type = Tok::Eof;
        out.self_closing = out.force_quirks = out.has_public = out.has_system = false;
        out.name.clear();
        out.data.clear();
        out.public_id.clear();
        out.system_id.clear();
        out.attrs.clear();

        if (content_ != Content::Data)
        {
            if (content_ == Content::ScriptData)
                script_token(out);
            else
                raw_token(out);
            return;
        }
        if (data_token(out))
            return;
    }
}

// false: nothing came of what was read ("</>", an empty CDATA section).
bool Tokenizer::data_token(Token& out)
{
    std::string ref;
    for (;;)
    {
        const int c = peek();
        if (c < 0)
            break;
        if (in_cdata_)
        {
            if (c == ']' && peek(1) == ']' && peek(2) == '>')
            {
                pos_ += 3;
                in_cdata_ = false;
                if (out.data.empty())
                    return false;
                return true;
            }
        }
        else if (c == '<')
        {
            const int n = peek(1);
            const bool is_markup = n == '!' || n == '?' || is_alpha(n) || (n == '/' && peek(2) >= 0);
            if (is_markup)
            {
                if (!out.data.empty())
                    return true;
                return markup(out);
            }
        }
        if (c == 0)
        {
            if (!out.data.empty())
                return true;
            ++pos_;
            out.type = Tok::Null;
            return true;
        }
        const size_t at = pos_;
        ref.clear();
        if (c == '&' && !in_cdata_)
            char_ref(ref, false);
        else
        {
            ref += (char)c;
            ++pos_;
        }
        const bool space = ref.size() == 1 && is_space((unsigned char)ref[0]);
        const Tok  type = space ? Tok::Space : Tok::Text;
        if (!out.data.empty() && type != out.type)
        {
            pos_ = at;
            return true;
        }
        out.type = type;
        out.data += ref;
    }
    return true;    // text before the end, or Eof
}

bool Tokenizer::markup(Token& out)
{
    const int n = peek(1);
    if (is_alpha(n))
    {
        ++pos_;
        tag(out, false);
        return true;
    }
    if (n == '/')
    {
        const int m = peek(2);
        if (is_alpha(m))
        {
            pos_ += 2;
            tag(out, true);
            return true;
        }
        if (m == '>')
        {
            pos_ += 3;
            return false;
        }
        pos_ += 2;
        bogus_comment(out);
        return true;
    }
    if (n == '?')
    {
        ++pos_;
        bogus_comment(out);
        return true;
    }
    // "<!"
    pos_ += 2;
    if (peek() == '-' && peek(1) == '-')
    {
        pos_ += 2;
        comment(out);
        return true;
    }
    static const char kDoctype[] = "doctype";
    size_t i = 0;
    while (i < 7 && peek(i) >= 0 && lower(peek(i)) == kDoctype[i])
        ++i;
    if (i == 7)
    {
        pos_ += 7;
        doctype(out);
        return true;
    }
    if (cdata_ && in_.substr(pos_, 7) == "[CDATA[")
    {
        pos_ += 7;
        in_cdata_ = true;
        return false;
    }
    bogus_comment(out);
    return true;
}

void Tokenizer::tag(Token& out, bool end)
{
    out.type = end ? Tok::EndTag : Tok::StartTag;
    for (int c = peek(); c >= 0 && !is_space(c) && c != '/' && c != '>'; c = peek())
    {
        append_byte(out.name, lower(c));
        ++pos_;
    }
    std::string name, value;
    for (;;)
    {
        while (is_space(peek()))
            ++pos_;
        int c = peek();
        if (c < 0)
            break;
        if (c == '>')
        {
            ++pos_;
            return;
        }
        if (c == '/')
        {
            ++pos_;
            if (peek() == '>')
            {
                ++pos_;
                out.self_closing = true;
                return;
            }
            continue;
        }
        name.clear();
        value.clear();
        do      // a leading '=' is part of the name
        {
            append_byte(name, lower(c));
            ++pos_;
            c = peek();
        } while (c >= 0 && !is_space(c) && c != '/' && c != '>' && c != '=');
        while (is_space(peek()))
            ++pos_;
        if (peek() == '=')
        {
            ++pos_;
            while (is_space(peek()))
                ++pos_;
            const int quote = peek();
            if (quote == '"' || quote == '\'')
            {
                ++pos_;
                for (c = peek(); c >= 0 && c != quote; c = peek())
                {
                    if (c == '&')
                        char_ref(value, true);
                    else
                    {
                        append_byte(value, c);
                        ++pos_;
                    }
                }
                if (c < 0)
                    break;
                ++pos_;
            }
            else
            {
                for (c = peek(); c >= 0 && !is_space(c) && c != '>'; c = peek())
                {
                    if (c == '&')
                        char_ref(value, true);
                    else
                    {
                        append_byte(value, c);
                        ++pos_;
                    }
                }
            }
        }
        bool seen = false;
        for (const Attr& a : out.attrs)
            seen = seen || a.name == name;
        if (!seen)
            out.attrs.push_back({ name, value });
    }
    // The input ended inside the tag: there is no tag.
    out.type = Tok::Eof;
}

void Tokenizer::comment(Token& out)
{
    // pos_ is after "<!--".
    out.type = Tok::Comment;
    if (peek() == '>')
    {
        ++pos_;
        return;
    }
    if (peek() == '-' && peek(1) == '>')
    {
        pos_ += 2;
        return;
    }
    const size_t start = pos_;
    size_t       stop = in_.size();
    for (size_t at = in_.find("--", pos_); at != std::string_view::npos; at = in_.find("--", at + 1))
    {
        if (at + 2 < in_.size() && in_[at + 2] == '>')
        {
            stop = at;
            pos_ = at + 3;
            break;
        }
        if (at + 3 < in_.size() && in_[at + 2] == '!' && in_[at + 3] == '>')
        {
            stop = at;
            pos_ = at + 4;
            break;
        }
    }
    std::string_view body = in_.substr(start, stop - start);
    if (stop == in_.size())
    {
        pos_ = in_.size();
        auto drop = [&body](std::string_view tail) {
            if (body.size() < tail.size() || body.substr(body.size() - tail.size()) != tail)
                return false;
            body.remove_suffix(tail.size());
            return true;
        };
        if (!drop("--!") && !drop("--"))
            drop("-");
    }
    for (char c : body)
        append_byte(out.data, (unsigned char)c);
}

void Tokenizer::bogus_comment(Token& out)
{
    out.type = Tok::Comment;
    for (int c = peek(); c >= 0; c = peek())
    {
        ++pos_;
        if (c == '>')
            break;
        append_byte(out.data, c);
    }
}

void Tokenizer::doctype(Token& out)
{
    out.type = Tok::Doctype;
    auto skip = [this] {
        while (is_space(peek()))
            ++pos_;
    };
    // Everything up to the next '>' is dropped.
    auto rest = [this](bool quirks, Token& t) {
        t.force_quirks = t.force_quirks || quirks;
        while (peek() >= 0 && peek() != '>')
            ++pos_;
        if (peek() == '>')
            ++pos_;
    };
    auto cut_short = [this, &out] {     // true at '>' or the end, where quirks are forced
        const int c = peek();
        if (c >= 0 && c != '>')
            return false;
        if (c == '>')
            ++pos_;
        out.force_quirks = true;
        return true;
    };
    // A quoted identifier; false if the doctype ended inside it.
    auto quoted = [this, &out](std::string& id) {
        const int quote = peek();
        ++pos_;
        for (int c = peek(); c >= 0 && c != quote && c != '>'; c = peek())
        {
            append_byte(id, c);
            ++pos_;
        }
        if (peek() == quote)
        {
            ++pos_;
            return true;
        }
        if (peek() == '>')
            ++pos_;
        out.force_quirks = true;
        return false;
    };
    auto keyword = [this](const char* word) {
        for (size_t i = 0; i < 6; ++i)
            if (peek(i) < 0 || lower(peek(i)) != word[i])
                return false;
        pos_ += 6;
        return true;
    };
    auto is_quote = [](int c) { return c == '"' || c == '\''; };

    skip();
    if (cut_short())
        return;
    for (int c = peek(); c >= 0 && !is_space(c) && c != '>'; c = peek())
    {
        append_byte(out.name, lower(c));
        ++pos_;
    }
    skip();
    if (peek() == '>')
    {
        ++pos_;
        return;
    }
    if (peek() < 0)
    {
        out.force_quirks = true;
        return;
    }
    const bool is_public = keyword("public");
    if (!is_public && !keyword("system"))
    {
        rest(true, out);
        return;
    }
    skip();
    if (cut_short())
        return;
    if (!is_quote(peek()))
    {
        rest(true, out);
        return;
    }
    if (is_public)
    {
        out.has_public = true;
        if (!quoted(out.public_id))
            return;
        skip();
        if (peek() == '>')
        {
            ++pos_;
            return;
        }
        if (peek() < 0)
        {
            out.force_quirks = true;
            return;
        }
        if (!is_quote(peek()))
        {
            rest(true, out);
            return;
        }
    }
    out.has_system = true;
    if (!quoted(out.system_id))
        return;
    skip();
    if (peek() < 0)
    {
        out.force_quirks = true;
        return;
    }
    rest(false, out);
}

// RCDATA, RAWTEXT and PLAINTEXT.
void Tokenizer::raw_token(Token& out)
{
    if (content_ != Content::Plaintext && at_end_tag())
    {
        content_ = Content::Data;
        pos_ += 2;
        tag(out, true);
        return;
    }
    while (peek() >= 0 && !(content_ != Content::Plaintext && at_end_tag()))
    {
        if (content_ == Content::Rcdata && peek() == '&')
            char_ref(out.data, false);
        else
        {
            append_byte(out.data, peek());
            ++pos_;
        }
    }
    if (!out.data.empty())
        out.type = Tok::Text;
}

// Script data, with the standard's two levels of "<!--" escaping, which decide
// which "</script>" ends the element.
void Tokenizer::script_token(Token& out)
{
    auto at_word = [this](const char* word) {
        size_t i = 0;
        for (; word[i]; ++i)
            if (peek(i) < 0 || lower(peek(i)) != word[i])
                return false;
        const int after = peek(i);
        return is_space(after) || after == '/' || after == '>';
    };
    auto take = [this, &out](size_t n) {
        out.data.append(in_.substr(pos_, n));
        pos_ += n;
    };

    if (script_state_ < 2 && at_end_tag())
    {
        content_ = Content::Data;
        script_state_ = 0;
        pos_ += 2;
        tag(out, true);
        return;
    }
    while (peek() >= 0 && !(script_state_ < 2 && at_end_tag()))
    {
        if (script_state_ == 0 && in_.substr(pos_, 4) == "<!--")
        {
            script_state_ = 1;
            take(2);            // its dashes may close it again: "<!-->"
        }
        else if (script_state_ != 0 && in_.substr(pos_, 3) == "-->")
        {
            script_state_ = 0;
            take(3);
        }
        else if (script_state_ == 1 && at_word("<script"))
        {
            script_state_ = 2;
            take(8);
        }
        else if (script_state_ == 2 && at_word("</script"))
        {
            script_state_ = 1;
            take(9);
        }
        else
        {
            append_byte(out.data, peek());
            ++pos_;
        }
    }
    if (!out.data.empty())
        out.type = Tok::Text;
}

} // namespace html
} // namespace doc
} // namespace dil
