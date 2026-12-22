// DIL compiler: tokenizer.
#pragma once

#include <string>
#include <vector>

#include "dil_ast.h"

namespace dilc {

enum class Tok
{
    End,
    Ident,
    Number,
    String,   // text is the raw body between the quotes, escapes unprocessed
    Punct,
    Raw,      // the body of a `native { ... }` block, verbatim
    Regex,    // /pattern/flags where a value starts: text is the pattern, verbatim
    Comment,  // only with keep_comments: `// ...` or `/* ... */`, text as written
};

struct Token
{
    Tok         kind   = Tok::End;
    Loc         loc;
    std::string text;
    double      num    = 0.0;
    Unit        unit   = Unit::None;
    bool        is_int = false;
    std::string flags;            // Regex: the letters after the closing '/'
    // String: the quote that opened it. A template literal is '`': its body is
    // rewritten into the form a double-quoted string has, so a template
    // nested in another's ${ } hole still interpolates (dilc review
    // 2026-10-19).
    char        quote  = '"';
    // A template literal whose body was rewritten (escaped braces, line
    // breaks): where each byte of `text` came from, for an error inside one of
    // its holes. Empty for every other token, whose body is verbatim.
    std::vector<Loc> src_locs;
    // Where it is in the source, in bytes: [begin, end). What the formatter
    // copies, so a token comes out exactly as it was written.
    size_t      begin  = 0;
    size_t      end    = 0;
};

// Tokenizes the whole source. Lexical errors are reported through `d` and the
// offending character is skipped, so one bad byte does not cascade.
//
// `multiline_strings` lets a quoted string run over line breaks, which the
// line-oriented .dil and .req never want and a .qry's SQL always does: the
// body keeps its line breaks, and the token's location is where it opened.
//
// `keep_comments` puts every comment in the stream as a Tok::Comment, for the
// formatter; the parsers never ask for it.
std::vector<Token> lex(const std::string& src, Diags& d, bool multiline_strings = false,
                       bool keep_comments = false);

// Whether `s` is well-formed UTF-8 (no overlongs, surrogates or code points
// past U+10FFFF). A path that is not cannot become a std::filesystem::path
// under dilc's UTF-8 code page -- the conversion throws -- so an import says
// so instead (dilc review 2026-11-01).
inline bool valid_utf8(const std::string& s)
{
    for (size_t i = 0; i < s.size();)
    {
        const unsigned char c = (unsigned char)s[i];
        size_t   n   = 0;
        unsigned cp  = 0;
        unsigned min = 0;
        if (c < 0x80)                { ++i; continue; }
        else if ((c & 0xE0) == 0xC0) { n = 1; cp = c & 0x1F; min = 0x80; }
        else if ((c & 0xF0) == 0xE0) { n = 2; cp = c & 0x0F; min = 0x800; }
        else if ((c & 0xF8) == 0xF0) { n = 3; cp = c & 0x07; min = 0x10000; }
        else
            return false;
        if (i + n >= s.size())   // the continuation bytes run past the end
            return false;
        for (size_t k = 1; k <= n; ++k)
        {
            const unsigned char b = (unsigned char)s[i + k];
            if ((b & 0xC0) != 0x80)
                return false;
            cp = (cp << 6) | (b & 0x3F);
        }
        if (cp < min || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF))
            return false;
        i += n + 1;
    }
    return true;
}

} // namespace dilc
