#include "dil_lexer.h"

#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace dilc {
namespace {

bool is_ident_start(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
}

bool is_ident_char(char c)
{
    return is_ident_start(c) || (c >= '0' && c <= '9');
}

bool is_digit(char c)
{
    return c >= '0' && c <= '9';
}

// Longest-first, so that "&&" is never mistaken for two "&" and "->" is never
// a "-" followed by ">".
const char* const kPunct[] = {
    "<=>",   // before "<=": a two-way binding
    // JavaScript's strict equality, which scripts write everywhere. A DIL
    // value has one type and is never converted to compare, so strict and
    // loose are the same test: read as "==" and "!=" (see below).
    "===", "!==",
    // The left shift is one token. The right shifts are not: `>>` also closes
    // `list<list<int>>`, so each '>' is its own token and the parser joins
    // the ones written tight together (see Parser::shift_op).
    "<<=", "<<",
    // JavaScript's exponent and its assignments, and the logical assignments
    // (dilc review 2026-10-28: each was "expected a value").
    "**=", "&&=", "||=", "??=", "**", "%=",
    "&&", "||", "==", "!=", "<=", ">=", "->", "..", "+=", "-=", "*=", "/=",
    "|=", "&=", "^=",
    "=>",    // A handler written as an arrow function: (link) => { ... }
    "++", "--",   // JavaScript's increment and decrement, as statements
    "??", "?.",   // JavaScript's nullish coalescing and optional chaining
    "{", "}", "(", ")", "[", "]",
    "+", "-", "*", "/", "%", "!", "<", ">", "?", ":", ";", ",", ".", "=", "|", "&", "^", "~",
};

class Lexer
{
public:
    Lexer(const std::string& src, Diags& d, bool multiline, bool comments)
        : s_(src), d_(d), multiline_(multiline), comments_(comments) {}

    std::vector<Token> run()
    {
        std::vector<Token> out;
        for (;;)
        {
            skip_trivia(&out);
            if (i_ >= s_.size())
            {
                out.push_back(make(Tok::End));
                out.back().begin = out.back().end = i_;
                return out;
            }

            const size_t at = i_;    // where this token starts, for its span
            const size_t n0 = out.size();
            lex_one(out);
            if (out.size() > n0 && out[n0].kind != Tok::Raw && out[n0].kind != Tok::Comment &&
                out[n0].end == 0)
            {
                out[n0].begin = at;
                out[n0].end   = i_;
            }
        }
    }

private:
    void lex_one(std::vector<Token>& out)
    {
        {
            const Loc  loc = here();
            const char c   = s_[i_];

            if (is_ident_start(c))
            {
                Token t = make(Tok::Ident);
                t.loc   = loc;
                const size_t start = i_;
                while (i_ < s_.size() && is_ident_char(s_[i_]))
                    advance();
                t.text  = s_.substr(start, i_ - start);
                t.begin = start;
                t.end   = i_;
                out.push_back(std::move(t));

                // `native { ... }` swallows its body whole: it is C++, not DIL.
                // `fragment { ... }` does the same for a ShaderEffect's GLSL,
                // which is full of braces that would otherwise be read as
                // string interpolation.
                //
                // Not where a value or a declared name is expected, though: there
                // `vertex { x: 1 }` is an ordinary identifier (a user struct,
                // say), not a shader stage (dilc review 2026-10-18).
                // (`native` is exempt from the exclusion: a handler's value is
                // written `onX: native { }`, and nothing user-named is `native`.)
                if ((out.back().text == "native" ||
                     ((out.back().text == "fragment" || out.back().text == "vertex") &&
                      !raw_block_excluded(out))))
                {
                    size_t       save = i_;
                    int          sl = line_, sc = col_;
                    const size_t kept = out.size();
                    skip_trivia(&out);
                    if (i_ < s_.size() && s_[i_] == '{')
                    {
                        out.push_back(raw_block());
                        return;
                    }
                    out.resize(kept);   // the comments are read again, where they belong
                    i_ = save; line_ = sl; col_ = sc;
                }
                return;
            }

            if (is_digit(c) || (c == '.' && i_ + 1 < s_.size() && is_digit(s_[i_ + 1])))
            {
                out.push_back(number(loc));
                return;
            }

            // JavaScript's template literal, `${a}:${b}`: DIL's own interpolated
            // string, "{a}:{b}", with its literal braces escaped.
            if (c == '`')
            {
                out.push_back(template_lit(loc));
                return;
            }

            // JavaScript's single-quoted strings too, as JavaScript writes them:
            // the same string, closed by the quote that opened it.
            if (c == '"' || c == '\'')
            {
                out.push_back(string_lit(loc, c));
                return;
            }

            // `/[0-9]+/` where a value starts is a regular expression literal:
            // after a ':', '(', ',', '=', an operator that takes a value on
            // its right, or `return`. Division always follows a value -- a
            // name, a number, a string, ')' or ']' -- so the two never meet.
            // (Or first of all, which only the expression in a string's hole
            // can be: "{/x/.test(s)}".)
            if (c == '/')
            {
                // In keep-comments mode a Comment token may sit between this
                // '/' and the token that says a value starts here; deciding
                // off the comment would read a regex as division, and the
                // formatter would then re-space its pattern (dilc review
                // 2026-10-18). Look past comments.
                size_t k = out.size();
                while (k > 0 && out[k - 1].kind == Tok::Comment)
                    --k;
                // ...and after the ')' that closes an if/while/for header:
                // `if (x) /a/.test(s)` (dilc review 2026-10-19).
                // DIL's own `if (a + b) / 2 > c { }` divides, though: there a
                // regex only when one closes on the line and is used, `/a/.`.
                if (k == 0 || regex_may_start(out[k - 1]) || (k - 1 == ctl_close_ && regex_used_ahead()))
                {
                    out.push_back(regex_lit(loc));
                    return;
                }
            }

            // A '%' glued to a number literal is a percentage, and number() has
            // already taken it. Anywhere else it is the modulo operator.

            bool matched = false;
            for (const char* p : kPunct)
            {
                const size_t n = std::strlen(p);
                if (s_.compare(i_, n, p) == 0)
                {
                    // `c ?.5 : 1` is a ternary over .5, as JavaScript reads it:
                    // `?.` is optional chaining only when no digit follows.
                    if (n == 2 && p[0] == '?' && p[1] == '.' && i_ + 2 < s_.size() && is_digit(s_[i_ + 2]))
                        continue;
                    Token t = make(Tok::Punct);
                    t.loc   = loc;
                    t.text  = p;
                    if (t.text == "===")
                        t.text = "==";
                    else if (t.text == "!==")
                        t.text = "!=";
                    for (size_t k = 0; k < n; ++k)
                        advance();
                    // Which ')' closes an `if (`, `while (`, `for (` or
                    // `with (` header, for the regex rule above.
                    if (t.text == "(")
                    {
                        size_t b = out.size();
                        while (b > 0 && out[b - 1].kind == Tok::Comment)
                            --b;
                        const bool header = b > 0 && out[b - 1].kind == Tok::Ident &&
                                            (out[b - 1].text == "if" || out[b - 1].text == "while" ||
                                             out[b - 1].text == "for" || out[b - 1].text == "with");
                        parens_.push_back(header);
                    }
                    else if (t.text == ")" && !parens_.empty())
                    {
                        if (parens_.back())
                            ctl_close_ = out.size();
                        parens_.pop_back();
                    }
                    out.push_back(std::move(t));
                    matched = true;
                    break;
                }
            }
            if (matched)
                return;

            // One error for one character, however many bytes UTF-8 writes
            // it in: `größe` is said once, with the letter that is wrong.
            size_t len = 1;
            if ((unsigned char)c >= 0xC0)
            {
                len = (unsigned char)c >= 0xF0 ? 4 : (unsigned char)c >= 0xE0 ? 3 : 2;
                for (size_t k = 1; k < len; ++k)
                    if (i_ + k >= s_.size() || ((unsigned char)s_[i_ + k] & 0xC0) != 0x80)
                    {
                        len = 1;
                        break;
                    }
            }
            if (len > 1)
                d_.error(loc, "unexpected character '" + s_.substr(i_, len) + "'; outside a string "
                              "and a comment, DIL is written in ASCII");
            else if ((unsigned char)c < 0x20 || (unsigned char)c >= 0x7F)
            {
                char hex[8];
                std::snprintf(hex, sizeof(hex), "%02X", (unsigned)(unsigned char)c);
                d_.error(loc, std::string("unexpected byte 0x") + hex);
            }
            else
                d_.error(loc, std::string("unexpected character '") + c + "'");
            for (size_t k = 0; k < len; ++k)
                advance();
        }
    }

private:
    Loc here() const { return { line_, col_ }; }

    Token make(Tok k)
    {
        Token t;
        t.kind = k;
        t.loc  = here();
        return t;
    }

    // A lone CR -- the old Mac line ending -- ends a line as LF and CRLF do
    // (dilc review 2026-10-19: a `//` comment in a CR-only file swallowed it).
    bool line_end_at(size_t i) const
    {
        return i < s_.size() &&
               (s_[i] == '\n' || (s_[i] == '\r' && (i + 1 >= s_.size() || s_[i + 1] != '\n')));
    }

    void advance()
    {
        // The CR of a CRLF is part of the line's end, not a column of it: what is
        // said at the end of a line (`expected '}'`) was one column further in
        // a file with CRLF endings than in the same file with LF.
        if (line_end_at(i_))      { ++line_; col_ = 1; }
        else if (s_[i_] != '\r')  { ++col_; }
        ++i_;
    }

    // Whether the byte at i is a line break of any kind (CR or LF).
    bool eol(size_t i) const { return i < s_.size() && (s_[i] == '\n' || s_[i] == '\r'); }

    // Spaces, line breaks and comments. With keep_comments each comment goes
    // into `out` as a token of its own, its text exactly as written.
    void skip_trivia(std::vector<Token>* out)
    {
        for (;;)
        {
            while (i_ < s_.size() && (s_[i_] == ' ' || s_[i_] == '\t' ||
                                      s_[i_] == '\r' || s_[i_] == '\n'))
                advance();

            const size_t at  = i_;
            const Loc    loc = here();
            if (i_ + 1 < s_.size() && s_[i_] == '/' && s_[i_ + 1] == '/')
            {
                while (i_ < s_.size() && !eol(i_))
                    advance();
                keep_comment(out, loc, at);
                continue;
            }
            if (i_ + 1 < s_.size() && s_[i_] == '/' && s_[i_ + 1] == '*')
            {
                advance(); advance();
                for (;;)
                {
                    if (i_ + 1 >= s_.size())
                    {
                        d_.error(loc, "unterminated /* comment");
                        i_ = s_.size();
                        break;
                    }
                    if (s_[i_] == '*' && s_[i_ + 1] == '/') { advance(); advance(); break; }
                    advance();
                }
                keep_comment(out, loc, at);
                continue;
            }
            return;
        }
    }

    void keep_comment(std::vector<Token>* out, Loc loc, size_t at)
    {
        if (!comments_ || !out)
            return;
        size_t e = i_;
        while (e > at && (s_[e - 1] == '\r' || s_[e - 1] == ' ' || s_[e - 1] == '\t'))
            --e;   // a `//` comment's text stops at the line, not at its trailing spaces
        Token t;
        t.kind  = Tok::Comment;
        t.loc   = loc;
        t.text  = s_.substr(at, e - at);
        t.begin = at;
        t.end   = e;
        out->push_back(std::move(t));
    }

    Token number(Loc loc)
    {
        const size_t start = i_;
        bool         dot   = false;

        // `0x400`, a whole number in hex, as flag values are often written.
        if (s_[i_] == '0' && i_ + 2 < s_.size() && (s_[i_ + 1] == 'x' || s_[i_ + 1] == 'X') &&
            std::isxdigit((unsigned char)s_[i_ + 2]))
        {
            advance(); advance();
            int digits = 0;   // past the leading zeros
            while (i_ < s_.size() && std::isxdigit((unsigned char)s_[i_]))
            {
                if (digits || s_[i_] != '0')
                    ++digits;
                advance();
            }
            Token t;
            t.kind   = Tok::Number;
            t.loc    = loc;
            t.text   = s_.substr(start, i_ - start);
            // Past 16 digits strtoull saturates, and the int-range message
            // then quoted 18446744073709551615 for what was written (dilc
            // review 2026-10-19).
            if (digits > 16)
            {
                d_.error(loc, "'" + t.text + "' is too large: a hex number has at most 16 digits "
                              "(64 bits), and an int holds 8 (0x7FFFFFFF)");
                t.num    = 0.0;
                t.is_int = true;
                t.unit   = Unit::None;
                return t;
            }
            t.num    = (double)std::strtoull(t.text.c_str(), nullptr, 16);
            t.is_int = true;
            t.unit   = Unit::None;
            return t;
        }

        while (i_ < s_.size() && (is_digit(s_[i_]) || (s_[i_] == '.' && !dot)))
        {
            if (s_[i_] == '.')
            {
                // Not a decimal point if what follows is a member access --
                // unless it is an exponent, `1.e5`, which JavaScript reads as
                // 100000 (dilc review 2026-10-19).
                const bool exp_next =
                    i_ + 2 < s_.size() && (s_[i_ + 1] == 'e' || s_[i_ + 1] == 'E') &&
                    (is_digit(s_[i_ + 2]) ||
                     ((s_[i_ + 2] == '+' || s_[i_ + 2] == '-') && i_ + 3 < s_.size() && is_digit(s_[i_ + 3])));
                if (!exp_next && (i_ + 1 >= s_.size() || !is_digit(s_[i_ + 1])))
                    break;
                if (exp_next)
                {
                    dot = true;
                    advance();   // the '.', the exponent read below
                    break;
                }
                dot = true;
            }
            advance();
        }

        // JavaScript's exponent, 1e3 or 2.5e-2: only when digits follow the
        // `e`, so a unit or a name right after a number is left alone.
        bool exp = false;
        if (i_ < s_.size() && (s_[i_] == 'e' || s_[i_] == 'E'))
        {
            size_t j = i_ + 1;
            if (j < s_.size() && (s_[j] == '+' || s_[j] == '-'))
                ++j;
            if (j < s_.size() && is_digit(s_[j]))
            {
                while (i_ < j)
                    advance();
                while (i_ < s_.size() && is_digit(s_[i_]))
                    advance();
                exp = true;
            }
        }

        Token t;
        t.kind   = Tok::Number;
        t.loc    = loc;
        t.text   = s_.substr(start, i_ - start);
        t.num    = std::strtod(t.text.c_str(), nullptr);
        // 1e999 overflows to infinity, which strtod reports without a word --
        // and floor(inf) == inf would even call it a whole number. The C++
        // written for it held `inff` (dilc review pass 2, 2026-10-18).
        if (std::isinf(t.num))
        {
            d_.error(loc, "number is too large: the most a DIL number (a double) holds "
                          "is about 1.8e308");
            t.num = 0.0;
        }
        // 1e3 is the whole number 1000; 1e-2 is not one.
        t.is_int = !dot && (!exp || t.num == std::floor(t.num));
        t.unit   = Unit::None;

        // `50%` is a percentage; `10%3` is ten modulo three, as JavaScript
        // reads it: the '%' is a unit only when nothing that starts a value
        // is glued to its other side.
        // So is a '%' before anything else only a value starts with -- `10%.5`,
        // `10%!x`, `10%~m`, `10%"3"`, `10%[1][0]` (dilc review 2026-10-28b).
        // Not before a sign: `width: 50%-10` is a percentage less ten, and
        // sema's reject_percent() says how to write a remainder there.
        if (i_ < s_.size() && s_[i_] == '%' &&
            !(i_ + 1 < s_.size() &&
              (is_ident_start(s_[i_ + 1]) || is_digit(s_[i_ + 1]) || s_[i_ + 1] == '(' ||
               (s_[i_ + 1] == '!' && !(i_ + 2 < s_.size() && s_[i_ + 2] == '=')) ||
               s_[i_ + 1] == '~' || s_[i_ + 1] == '[' || s_[i_ + 1] == '"' || s_[i_ + 1] == '\'' ||
               s_[i_ + 1] == '`' || (s_[i_ + 1] == '.' && i_ + 2 < s_.size() && is_digit(s_[i_ + 2])))))
        {
            t.unit = Unit::Percent;
            advance();
        }
        else if (s_.compare(i_, 2, "px") == 0 && (i_ + 2 >= s_.size() || !is_ident_char(s_[i_ + 2])))
        {
            t.unit = Unit::Px;
            advance(); advance();
        }
        else if (s_.compare(i_, 2, "dp") == 0 && (i_ + 2 >= s_.size() || !is_ident_char(s_[i_ + 2])))
        {
            t.unit = Unit::Dp;
            advance(); advance();
        }
        // Scale-independent, Android's own. 16sp is 16dp times the
        // system font-size setting.
        else if (s_.compare(i_, 2, "sp") == 0 && (i_ + 2 >= s_.size() || !is_ident_char(s_[i_ + 2])))
        {
            t.unit = Unit::Sp;
            advance(); advance();
        }
        // A duration, which only an animation takes: 200ms, 0.3s.
        else if (s_.compare(i_, 2, "ms") == 0 && (i_ + 2 >= s_.size() || !is_ident_char(s_[i_ + 2])))
        {
            t.unit = Unit::Ms;
            advance(); advance();
        }
        else if (i_ < s_.size() && s_[i_] == 's' && (i_ + 1 >= s_.size() || !is_ident_char(s_[i_ + 1])))
        {
            t.unit = Unit::Sec;
            advance();
        }
        return t;
    }

    Token template_lit(Loc loc)
    {
        advance();   // the opening backtick
        std::string      text;
        std::vector<Loc> at;   // per byte of text, where in the file it came from
        // Appends `s`, every byte of it written for the character at the cursor.
        const auto put = [&](const char* s, size_t n) {
            const Loc l = here();
            for (size_t k = 0; k < n; ++k)
            {
                text.push_back(s[k]);
                at.push_back(l);
            }
        };
        const auto put1 = [&](char c) { put(&c, 1); };
        for (;;)
        {
            if (i_ >= s_.size())
            {
                d_.error(loc, "unterminated template literal");
                break;
            }
            const char ch = s_[i_];
            if (ch == '`')
            {
                advance();
                break;
            }
            if (ch == '\\' && i_ + 1 < s_.size())
            {
                // The template's own escapes, \` and \$, name characters a
                // DIL string needs no escape for.
                const char n = s_[i_ + 1];
                if (n != '`' && n != '$')
                    put1(ch);
                advance();
                put1(s_[i_]);
                advance();
                // `\u{1F600}`: the braces are the escape's own, as a DIL
                // string reads them, not literal ones to escape (dilc review
                // 2026-11-01: it came out as the text \u{1F600}).
                if (n == 'u' && i_ < s_.size() && s_[i_] == '{')
                {
                    size_t j = i_ + 1;
                    while (j < s_.size() && std::isxdigit((unsigned char)s_[j]))
                        ++j;
                    if (j < s_.size() && s_[j] == '}' && j > i_ + 1)
                        while (i_ <= j)
                        {
                            put1(s_[i_]);
                            advance();
                        }
                }
                continue;
            }
            if (ch == '$' && i_ + 1 < s_.size() && s_[i_ + 1] == '{')
            {
                // A hole: its expression as written, braces and all, in the
                // form a DIL string's hole has -- a quote or a backslash in it
                // escaped, which is what string_expr() undoes -- so that
                // `${a ? "}" : "{"}` comes out the same way `"{a ? \"}\" :
                // \"{\"}"` would. Braces inside a nested string are text; a
                // template nested in the hole is such a string too.
                advance();
                put1('{');
                advance();
                int  depth = 1;
                char quote = 0;
                while (i_ < s_.size() && depth > 0)
                {
                    const char e = s_[i_];
                    if (eol(i_))
                        break;
                    if (quote)
                    {
                        if (e == '\\' && i_ + 1 < s_.size())
                        {
                            put("\\\\", 2);
                            advance();
                            // The escaped character in the form the hole's
                            // other characters take: a quote or a backslash
                            // escaped again (`${'\\'}` came out three
                            // backslashes, and the hole never closed; dilc
                            // review 2026-10-28b).
                            if (s_[i_] == '"')
                                put("\\\"", 2);
                            else if (s_[i_] == '\\')
                                put("\\\\", 2);
                            else
                                put1(s_[i_]);
                            advance();
                            continue;
                        }
                        if (e == quote)
                            quote = 0;
                    }
                    else if (e == '"' || e == '\'' || e == '`')
                        quote = e;
                    else if (e == '{')
                        ++depth;
                    else if (e == '}' && --depth == 0)
                        break;
                    if (e == '"')
                        put("\\\"", 2);
                    else if (e == '\\')
                        put("\\\\", 2);
                    else
                        put1(e);
                    advance();
                }
                if (i_ < s_.size() && s_[i_] == '}')
                {
                    put1('}');
                    advance();   // the hole's '}'
                }
                else
                {
                    d_.error(loc, "a template literal's ${ } is never closed");
                    put1('}');
                }
                continue;
            }
            // JavaScript normalises a template's line endings: \r\n and a lone
            // \r both come out as \n (dilc review pass 2, 2026-10-18).
            if (ch == '\r')
            {
                if (i_ + 1 >= s_.size() || s_[i_ + 1] != '\n')
                    put("\\n", 2);
                advance();
                continue;
            }
            if (ch == '{' || ch == '}')
                put1('\\');
            // A string token is one line; the line break is its escape.
            if (ch == '\n')
                put("\\n", 2);
            else
                put1(ch);
            advance();
        }
        Token t;
        t.kind     = Tok::String;
        t.loc      = loc;
        t.quote    = '`';
        t.text     = text;
        t.src_locs = std::move(at);
        return t;
    }

    Token string_lit(Loc loc, char quote = '"')
    {
        advance();   // opening quote

        const size_t start = i_;
        for (;;)
        {
            if (i_ >= s_.size() || (eol(i_) && !multiline_))
            {
                d_.error(loc, "unterminated string literal");
                break;
            }
            if (s_[i_] == '\\' && i_ + 1 < s_.size())
            {
                // A backslash before a CRLF continues the line over both
                // bytes; it took the CR alone and stopped at the LF.
                const bool crlf = s_[i_ + 1] == '\r' && i_ + 2 < s_.size() && s_[i_ + 2] == '\n';
                advance(); advance();
                if (crlf)
                    advance();
                continue;
            }
            if (s_[i_] == quote)                      break;
            advance();
        }

        Token t;
        t.kind  = Tok::String;
        t.loc   = loc;
        t.quote = quote;
        t.text  = s_.substr(start, i_ - start);   // raw: escapes handled by the parser
        if (i_ < s_.size() && s_[i_] == quote)
            advance();
        return t;
    }

    // Whether the identifier just pushed (native/fragment/vertex) sits where a
    // value or a declared name is expected -- after ':', '=', an operator,
    // `struct` and the like -- so a '{' after it opens a struct literal or a
    // body, never a raw block to swallow (dilc review 2026-10-18).
    static bool raw_block_excluded(const std::vector<Token>& out)
    {
        size_t k = out.size() - 1;   // the identifier itself
        while (k > 0 && out[k - 1].kind == Tok::Comment)
            --k;
        if (k == 0)
            return false;
        const Token& p = out[k - 1];
        if (p.kind == Tok::Ident)
            return p.text == "return" || p.text == "struct" || p.text == "enum" ||
                   p.text == "component";
        if (p.kind != Tok::Punct)
            return false;
        for (const char* t : { ":", "=", "(", ",", "[", "?", "+", "-", "*", "/", "%",
                               "<", ">", "<=", ">=", "==", "!=", "&&", "||", "!",
                               "&", "|", "^", "<=>", "??", "**" })
            if (p.text == t)
                return true;
        return false;
    }

    static bool regex_may_start(const Token& prev)
    {
        if (prev.kind == Tok::Ident)
            return prev.text == "return" || prev.text == "case" || prev.text == "in" ||
                   prev.text == "of" || prev.text == "typeof" || prev.text == "throw";
        if (prev.kind != Tok::Punct)
            return false;
        // After an operator that takes a value on its right, too: `1 + /\d/.exec(s).index`
        // (dilc review 2026-10-19). Not after `++`/`--`, which follow a value.
        for (const char* p : { ":", "(", ",", "=", "==", "!=", "[", "!", "&&", "||", "?", "{",
                               ";", "=>", "+", "-", "*", "/", "%", "<", ">", "<=", ">=", "&",
                               "|", "^", "~", "<<", "+=", "-=", "*=", "/=", "|=", "&=", "^=",
                               "<<=", "??", "<=>", "**", "**=", "%=", "&&=", "||=", "??=" })
            if (prev.text == p)
                return true;
        return false;
    }

    // At a '/': whether a regex literal closes on this line and a '.' follows
    // its flags, as `/a/.test(s)` -- without moving.
    bool regex_used_ahead() const
    {
        size_t j        = i_ + 1;
        bool   in_class = false;
        for (; j < s_.size() && !eol(j); ++j)
        {
            const char ch = s_[j];
            if (ch == '\\') { ++j; continue; }
            if (ch == '[')                   in_class = true;
            else if (ch == ']')              in_class = false;
            else if (ch == '/' && !in_class) break;
        }
        if (j >= s_.size() || s_[j] != '/')
            return false;
        ++j;
        while (j < s_.size() && is_ident_char(s_[j]))
            ++j;
        return j < s_.size() && s_[j] == '.';
    }

    Token regex_lit(Loc loc)
    {
        advance();   // the opening '/'

        const size_t start    = i_;
        bool         in_class = false;   // a '/' inside [...] does not end it
        for (;;)
        {
            if (i_ >= s_.size() || eol(i_))
            {
                d_.error(loc, "unterminated regular expression");
                break;
            }
            const char ch = s_[i_];
            if (ch == '\\' && i_ + 1 < s_.size()) { advance(); advance(); continue; }
            if (ch == '[')                          in_class = true;
            else if (ch == ']')                     in_class = false;
            else if (ch == '/' && !in_class)        break;
            advance();
        }

        Token t;
        t.kind = Tok::Regex;
        t.loc  = loc;
        t.text = s_.substr(start, i_ - start);
        if (i_ < s_.size() && s_[i_] == '/')
            advance();
        const size_t flags = i_;
        while (i_ < s_.size() && is_ident_char(s_[i_]))
            advance();
        t.flags = s_.substr(flags, i_ - flags);
        return t;
    }

    Token raw_block()
    {
        const Loc loc = here();
        advance();   // '{'

        // Braces are counted as C++ (and GLSL) sees them: not inside a string,
        // a character, a raw string or a comment, so `"}"` or `// }` inside
        // the block does not end it.
        const size_t start = i_;
        int          depth = 1;
        const size_t n     = s_.size();
        auto skip_quoted = [&](char q) {
            advance();   // the opening quote
            while (i_ < n && s_[i_] != q && !eol(i_))
            {
                if (s_[i_] == '\\' && i_ + 1 < n)
                    advance();
                advance();
            }
            if (i_ < n && s_[i_] == q)
                advance();
        };
        while (i_ < n)
        {
            const char ch = s_[i_];
            if (ch == '/' && i_ + 1 < n && s_[i_ + 1] == '/')
            {
                while (i_ < n && !eol(i_))
                    advance();
                continue;
            }
            if (ch == '/' && i_ + 1 < n && s_[i_ + 1] == '*')
            {
                // A `/*` never closed would swallow the rest of the file into
                // this block, and every brace after it, with a cascade at the
                // end: said once, where it opens, and the comment taken to end
                // with its line so the block can still find its '}' (dilc
                // review 2026-10-19).
                const Loc    at   = here();
                const size_t save = i_;
                const int    sl = line_, sc = col_;
                advance(); advance();
                while (i_ < n && !(s_[i_] == '*' && i_ + 1 < n && s_[i_ + 1] == '/'))
                    advance();
                if (i_ < n)
                {
                    advance(); advance();
                    continue;
                }
                d_.error(at, "the block comment opened at line " + std::to_string(at.line) +
                             " is never closed; end it with */");
                i_ = save; line_ = sl; col_ = sc;
                while (i_ < n && !eol(i_))
                    advance();
                continue;
            }
            // The identifier characters right before a quote: a literal's
            // prefix (R, u8R, LR ..., u8, u, U, L), a digit separator's
            // number, or nothing.
            std::string before;
            if (ch == '"' || ch == '\'')
            {
                size_t j = i_;
                while (j > start && is_ident_char(s_[j - 1]))
                    --j;
                before = s_.substr(j, i_ - j);
            }
            const bool raw = ch == '"' && (before == "R" || before == "u8R" || before == "uR" ||
                                           before == "UR" || before == "LR");
            if (raw)
            {
                // R"delim( ... )delim"
                advance();
                std::string delim;
                while (i_ < n && s_[i_] != '(' && delim.size() < 16)
                {
                    delim += s_[i_];
                    advance();
                }
                const std::string close = ")" + delim + "\"";
                while (i_ < n && s_.compare(i_, close.size(), close) != 0)
                    advance();
                for (size_t k = 0; k < close.size() && i_ < n; ++k)
                    advance();
                continue;
            }
            if (ch == '"')
            {
                skip_quoted('"');
                continue;
            }
            // A quote after a number is C++14's digit separator (1'000'000),
            // not a character literal; after nothing or a character prefix
            // (L'x', u8'x') it is one.
            if (ch == '\'' && (before.empty() || before == "u8" || before == "u" || before == "U" ||
                               before == "L"))
            {
                skip_quoted('\'');
                continue;
            }
            if (ch == '{') ++depth;
            else if (ch == '}' && --depth == 0) break;
            advance();
        }

        Token t;
        t.kind  = Tok::Raw;
        t.loc   = loc;
        t.text  = s_.substr(start, i_ - start);
        t.begin = start - 1;   // the '{'
        if (i_ < s_.size()) advance();   // '}'
        else                d_.error(loc, "unterminated native { } block");
        t.end = i_;
        return t;
    }

    const std::string& s_;
    Diags&             d_;
    bool               multiline_ = false;
    bool               comments_  = false;
    size_t             i_     = 0;
    int                line_  = 1;
    int                col_   = 1;
    std::vector<bool>  parens_;               // per open '(': does it open an if/while/for header
    size_t             ctl_close_ = (size_t)-1;   // the index of the last ')' that closed one
};

} // namespace

std::vector<Token> lex(const std::string& src, Diags& d, bool multiline_strings, bool keep_comments)
{
    return Lexer(src, d, multiline_strings, keep_comments).run();
}

} // namespace dilc
