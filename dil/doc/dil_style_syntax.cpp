// DIL - CSS syntax. See dil_style_syntax.h.
#include "dil/doc/dil_style_syntax.h"

#include <math.h>

namespace dil {
namespace doc {
namespace css {

std::string lower(std::string_view s)
{
    std::string out(s);
    for (char& c : out)
        if (c >= 'A' && c <= 'Z')
            c = (char)(c + 32);
    return out;
}

bool iequals(std::string_view a, std::string_view b)
{
    if (a.size() != b.size())
        return false;
    for (size_t i = 0; i < a.size(); ++i)
    {
        const char x = a[i] >= 'A' && a[i] <= 'Z' ? (char)(a[i] + 32) : a[i];
        const char y = b[i] >= 'A' && b[i] <= 'Z' ? (char)(b[i] + 32) : b[i];
        if (x != y)
            return false;
    }
    return true;
}

namespace {

// Blocks nested deeper than this are read flat, so that neither building nor
// destroying the tree recurses without bound.
constexpr int kMaxDepth = 32;

bool is_newline(int c) { return c == '\n' || c == '\r' || c == '\f'; }
bool is_space(int c) { return c == ' ' || c == '\t' || is_newline(c); }
bool is_digit(int c) { return c >= '0' && c <= '9'; }
int  hex_value(int c)
{
    if (is_digit(c))
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return c - 'a' + 10;
    if (c >= 'A' && c <= 'F')
        return c - 'A' + 10;
    return -1;
}
bool is_name_start(int c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' || c >= 0x80;
}
bool is_name(int c) { return is_name_start(c) || is_digit(c) || c == '-'; }

void put_utf8(std::string& out, uint32_t cp)
{
    if (cp < 0x80)
        out += (char)cp;
    else if (cp < 0x800)
    {
        out += (char)(0xC0 | (cp >> 6));
        out += (char)(0x80 | (cp & 0x3F));
    }
    else if (cp < 0x10000)
    {
        out += (char)(0xE0 | (cp >> 12));
        out += (char)(0x80 | ((cp >> 6) & 0x3F));
        out += (char)(0x80 | (cp & 0x3F));
    }
    else
    {
        out += (char)(0xF0 | (cp >> 18));
        out += (char)(0x80 | ((cp >> 12) & 0x3F));
        out += (char)(0x80 | ((cp >> 6) & 0x3F));
        out += (char)(0x80 | (cp & 0x3F));
    }
}

class Tokenizer
{
public:
    explicit Tokenizer(std::string_view in) : in_(in) {}

    // false at the end of input.
    bool next(Value& out);

private:
    int peek(size_t ahead = 0) const
    {
        return pos_ + ahead < in_.size() ? (unsigned char)in_[pos_ + ahead] : -1;
    }
    bool valid_escape(size_t at) const { return peek(at) == '\\' && !is_newline(peek(at + 1)); }
    bool starts_ident(size_t at) const
    {
        const int c = peek(at);
        if (c == '-')
            return is_name_start(peek(at + 1)) || peek(at + 1) == '-' || valid_escape(at + 1);
        return is_name_start(c) || valid_escape(at);
    }
    bool starts_number() const
    {
        const int c = peek();
        if (c == '+' || c == '-')
            return is_digit(peek(1)) || (peek(1) == '.' && is_digit(peek(2)));
        if (c == '.')
            return is_digit(peek(1));
        return is_digit(c);
    }
    void newline()      // one newline, CRLF being one
    {
        if (peek() == '\r' && peek(1) == '\n')
            ++pos_;
        ++pos_;
    }
    void        escape(std::string& out);       // past the backslash
    std::string name();
    void        numeric(Value& out);
    void        ident_like(Value& out);
    void        url(Value& out);
    void        bad_url(Value& out);
    void        string(Value& out, int quote);

    std::string_view in_;
    size_t pos_ = 0;
};

void Tokenizer::escape(std::string& out)
{
    int c = peek();
    if (c < 0)
    {
        put_utf8(out, 0xFFFD);
        return;
    }
    if (hex_value(c) >= 0)
    {
        uint32_t cp = 0;
        for (int i = 0; i < 6 && hex_value(peek()) >= 0; ++i)
            cp = cp * 16 + (uint32_t)hex_value((unsigned char)in_[pos_++]);
        if (is_newline(peek()))
            newline();
        else if (is_space(peek()))
            ++pos_;
        if (cp == 0 || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF))
            cp = 0xFFFD;
        put_utf8(out, cp);
        return;
    }
    // Any other character, with all of its bytes.
    out += in_[pos_++];
    while (peek() >= 0x80 && peek() < 0xC0)
        out += in_[pos_++];
}

std::string Tokenizer::name()
{
    std::string out;
    for (;;)
    {
        const int c = peek();
        if (c >= 0 && is_name(c))
        {
            out += (char)c;
            ++pos_;
        }
        else if (c == 0)
        {
            put_utf8(out, 0xFFFD);
            ++pos_;
        }
        else if (valid_escape(0))
        {
            ++pos_;
            escape(out);
        }
        else
            return out;
    }
}

void Tokenizer::numeric(Value& out)
{
    const size_t start = pos_;
    double sign = 1.0, value = 0.0;
    bool integer = true;
    if (peek() == '+' || peek() == '-')
        sign = in_[pos_++] == '-' ? -1.0 : 1.0;
    while (is_digit(peek()))
        value = value * 10.0 + (in_[pos_++] - '0');
    if (peek() == '.' && is_digit(peek(1)))
    {
        integer = false;
        ++pos_;
        double scale = 0.1;
        while (is_digit(peek()))
        {
            value += (in_[pos_++] - '0') * scale;
            scale *= 0.1;
        }
    }
    const int e = peek();
    if ((e == 'e' || e == 'E')
        && (is_digit(peek(1)) || ((peek(1) == '+' || peek(1) == '-') && is_digit(peek(2)))))
    {
        integer = false;
        ++pos_;
        int exp_sign = 1, exp = 0;
        if (peek() == '+' || peek() == '-')
            exp_sign = in_[pos_++] == '-' ? -1 : 1;
        while (is_digit(peek()))
        {
            const int d = in_[pos_++] - '0';
            if (exp < 100)
                exp = exp * 10 + d;
        }
        value *= pow(10.0, exp_sign * exp);
    }
    if (!(value < 1e9))     // also an overflow to infinity
        value = 1e9;
    out.number = (float)(sign * value);
    out.integer = integer;
    out.repr = std::string(in_.substr(start, pos_ - start));
    if (starts_ident(0))
    {
        out.type = T::Dimension;
        out.text = name();
    }
    else if (peek() == '%')
    {
        out.type = T::Percentage;
        ++pos_;
    }
    else
        out.type = T::Number;
}

void Tokenizer::bad_url(Value& out)
{
    out.type = T::BadUrl;
    out.text.clear();
    while (peek() >= 0)
    {
        if (peek() == ')')
        {
            ++pos_;
            return;
        }
        if (valid_escape(0))
        {
            ++pos_;
            std::string skipped;
            escape(skipped);
        }
        else
            ++pos_;
    }
}

void Tokenizer::url(Value& out)
{
    out.type = T::Url;
    while (is_space(peek()))
        ++pos_;
    for (;;)
    {
        const int c = peek();
        if (c < 0)
            return;
        if (c == ')')
        {
            ++pos_;
            return;
        }
        if (is_space(c))
        {
            while (is_space(peek()))
                ++pos_;
            if (peek() < 0)
                return;
            if (peek() == ')')
            {
                ++pos_;
                return;
            }
            bad_url(out);
            return;
        }
        if (c == '"' || c == '\'' || c == '(' || (c > 0 && c < 32 && !is_space(c)) || c == 127)
        {
            bad_url(out);
            return;
        }
        if (c == '\\')
        {
            if (!valid_escape(0))
            {
                bad_url(out);
                return;
            }
            ++pos_;
            escape(out.text);
            continue;
        }
        out.text += (char)c;
        ++pos_;
    }
}

void Tokenizer::ident_like(Value& out)
{
    out.text = name();
    if (peek() != '(')
    {
        out.type = T::Ident;
        return;
    }
    ++pos_;
    if (iequals(out.text, "url"))
    {
        size_t at = 0;
        while (is_space(peek(at)))
            ++at;
        if (peek(at) != '"' && peek(at) != '\'')
        {
            out.text.clear();
            url(out);
            return;
        }
    }
    out.type = T::Function;
}

void Tokenizer::string(Value& out, int quote)
{
    out.type = T::String;
    for (;;)
    {
        const int c = peek();
        if (c < 0)
            return;
        if (c == quote)
        {
            ++pos_;
            return;
        }
        if (is_newline(c))
        {
            out.type = T::BadString;
            out.text.clear();
            return;
        }
        if (c == '\\')
        {
            ++pos_;
            if (peek() < 0)
                return;
            if (is_newline(peek()))
                newline();
            else
                escape(out.text);
            continue;
        }
        out.text += (char)c;
        ++pos_;
    }
}

bool Tokenizer::next(Value& out)
{
    out = Value();
    while (peek() == '/' && peek(1) == '*')
    {
        const size_t end = in_.find("*/", pos_ + 2);
        pos_ = end == std::string_view::npos ? in_.size() : end + 2;
    }
    const int c = peek();
    if (c < 0)
        return false;

    if (is_space(c))
    {
        while (is_space(peek()))
            ++pos_;
        out.type = T::Space;
        return true;
    }
    if (c == '"' || c == '\'')
    {
        ++pos_;
        string(out, c);
        return true;
    }
    if (c == '#')
    {
        ++pos_;
        if ((peek() >= 0 && is_name(peek())) || valid_escape(0))
        {
            out.type = T::Hash;
            out.id_hash = starts_ident(0);
            out.text = name();
        }
        else
            out.text = "#";
        return true;
    }
    if (starts_number())
    {
        numeric(out);
        return true;
    }
    if (c == '-' && peek(1) == '-' && peek(2) == '>')
    {
        pos_ += 3;
        out.type = T::Cdc;
        return true;
    }
    if (starts_ident(0))
    {
        ident_like(out);
        return true;
    }
    if (c == '<' && peek(1) == '!' && peek(2) == '-' && peek(3) == '-')
    {
        pos_ += 4;
        out.type = T::Cdo;
        return true;
    }
    if (c == '@' && starts_ident(1))
    {
        ++pos_;
        out.type = T::AtKeyword;
        out.text = name();
        return true;
    }
    ++pos_;
    switch (c)
    {
    case '(': out.type = T::Paren; break;
    case ')': out.type = T::CloseParen; break;
    case '[': out.type = T::Square; break;
    case ']': out.type = T::CloseSquare; break;
    case '{': out.type = T::Curly; break;
    case '}': out.type = T::CloseCurly; break;
    case ',': out.type = T::Comma; break;
    case ':': out.type = T::Colon; break;
    case ';': out.type = T::Semicolon; break;
    default:
        out.type = T::Delim;
        out.text = std::string(1, (char)c);
        break;
    }
    return true;
}

T closer_of(T open)
{
    switch (open)
    {
    case T::Function:
    case T::Paren:  return T::CloseParen;
    case T::Square: return T::CloseSquare;
    case T::Curly:  return T::CloseCurly;
    default:        return T::Delim;
    }
}

// Reads into `out` until `close` (or the end of input).
void read_until(Tokenizer& tokens, T close, int depth, Values& out)
{
    Value v;
    while (tokens.next(v))
    {
        if (v.type == close)
            return;
        const T inner = closer_of(v.type);
        if (inner != T::Delim && depth < kMaxDepth)
            read_until(tokens, inner, depth + 1, v.children);
        out.push_back(std::move(v));
    }
}

bool is_space_value(const Value& v) { return v.type == T::Space; }

} // namespace

Values parse_values(std::string_view input)
{
    Tokenizer tokens(input);
    Values out;
    Value v;
    while (tokens.next(v))
    {
        const T inner = closer_of(v.type);
        if (inner != T::Delim)
            read_until(tokens, inner, 1, v.children);
        out.push_back(std::move(v));
    }
    return out;
}

std::vector<Rule> parse_rules(const Values& values, bool top_level)
{
    std::vector<Rule> out;
    size_t i = 0;
    const size_t n = values.size();
    while (i < n)
    {
        const Value& first = values[i];
        if (is_space_value(first) || (top_level && (first.type == T::Cdo || first.type == T::Cdc)))
        {
            ++i;
            continue;
        }
        Rule rule;
        if (first.type == T::AtKeyword)
        {
            rule.at = true;
            rule.name = lower(first.text);
            ++i;
        }
        for (; i < n; ++i)
        {
            const Value& v = values[i];
            if (v.type == T::Curly)
            {
                rule.has_block = true;
                rule.block = v.children;
                ++i;
                break;
            }
            if (rule.at && v.type == T::Semicolon)
            {
                ++i;
                break;
            }
            rule.prelude.push_back(v);
        }
        // A style rule that never reached its block is dropped.
        if (rule.at || rule.has_block)
            out.push_back(std::move(rule));
    }
    return out;
}

std::vector<Declaration> parse_declarations(const Values& values)
{
    std::vector<Declaration> out;
    size_t i = 0;
    const size_t n = values.size();
    while (i < n)
    {
        const Value& first = values[i];
        if (is_space_value(first) || first.type == T::Semicolon)
        {
            ++i;
            continue;
        }
        size_t end = i;
        while (end < n && values[end].type != T::Semicolon)
            ++end;
        if (first.type == T::AtKeyword)
        {
            // An at-rule ends at its block or at ';'.
            while (i < end && values[i].type != T::Curly)
                ++i;
            if (i < end)
                ++i;
            continue;
        }
        size_t at = i + 1;
        while (at < end && is_space_value(values[at]))
            ++at;
        if (first.type == T::Ident && at < end && values[at].type == T::Colon)
        {
            ++at;
            size_t last = end;
            while (at < last && is_space_value(values[at]))
                ++at;
            while (last > at && is_space_value(values[last - 1]))
                --last;
            Declaration d;
            d.name = first.text.compare(0, 2, "--") == 0 ? first.text : lower(first.text);
            // "! important" at the end, with any white space around the '!'.
            if (last - at >= 2 && values[last - 1].type == T::Ident && iequals(values[last - 1].text, "important"))
            {
                size_t bang = last - 1;
                while (bang > at && is_space_value(values[bang - 1]))
                    --bang;
                if (bang > at && values[bang - 1].delim('!'))
                {
                    d.important = true;
                    last = bang - 1;
                    while (last > at && is_space_value(values[last - 1]))
                        --last;
                }
            }
            d.value.assign(values.begin() + (ptrdiff_t)at, values.begin() + (ptrdiff_t)last);
            out.push_back(std::move(d));
        }
        i = end;
    }
    return out;
}

} // namespace css
} // namespace doc
} // namespace dil
