// dilc: a string as a C++ narrow string literal. One function for the .dil
// emitter, the .req emitter and the catalog writer, so every literal the
// compiler writes is escaped the same way.
#pragma once

#include <cstdio>
#include <string>

namespace dilc {

// `s` as a C++ string literal expression: `"..."`, or several adjacent
// pieces when it is long.
//
// A control character is written in octal, three digits, so it never runs on
// into a hex digit after it the way "\x01" followed by "A" would. Anything
// else that is not a quote, a backslash or a newline is written as it is,
// UTF-8 included.
//
// MSVC refuses one piece longer than 16380 bytes (C2026), while any number of
// adjacent pieces concatenate; the preview is an MSVC build, so a literal is
// cut into pieces of at most `piece` escaped bytes, well under that.
inline std::string cxx_string_literal(const std::string& s, size_t piece = 8000)
{
    std::string out = "\"";
    size_t      run = 0;   // escaped bytes in the current piece
    for (char c : s)
    {
        // (Between two characters, never inside one: a piece that ends part
        // way through a UTF-8 sequence leaves a source file that is not UTF-8,
        // which a compiler is free to refuse or to repair: dilc review
        // 2027-01-01.)
        if (run >= piece && ((unsigned char)c & 0xC0) != 0x80)
        {
            out += "\" \"";
            run = 0;
        }
        const size_t before = out.size();
        switch (c)
        {
        case '\\': out += "\\\\"; break;
        case '"':  out += "\\\""; break;
        case '\n': out += "\\n";  break;
        case '\r': out += "\\r";  break;
        case '\t': out += "\\t";  break;
        // "??" would start a trigraph, which -Wtrigraphs flags; break the
        // pair (dilc review pass 2, 2026-10-18).
        case '?':
            if (!out.empty() && out.back() == '?')
                out += "\\?";
            else
                out.push_back('?');
            break;
        default:
            if ((unsigned char)c < 0x20)
            {
                char buf[8];
                std::snprintf(buf, sizeof(buf), "\\%03o", (unsigned)(unsigned char)c);
                out += buf;
            }
            else
                out.push_back(c);
            break;
        }
        run += out.size() - before;
    }
    out += "\"";
    return out;
}

} // namespace dilc
