// DIL compiler: debug-lines mode. See dil_debug_lines.h.
#include "dil_debug_lines.h"

#include <cstdio>
#include <cstdlib>

namespace dilc {

namespace {

std::string quoted(const std::string& path)
{
    std::string r = "\"";
    for (char ch : path)
    {
        if (ch == '\\' || ch == '"')
            r += '\\';
        r += ch;
    }
    return r + "\"";
}

bool blank(const std::string& s, size_t from, size_t to)
{
    for (size_t i = from; i < to; ++i)
        if (s[i] != ' ' && s[i] != '\t' && s[i] != '\r')
            return false;
    return true;
}

} // namespace

std::string dl::finish(const std::string& text, const std::string& dil, const std::string& self)
{
    if (text.find('\x01') == std::string::npos)
        return text;

    const std::string qdil  = quoted(dil);
    const std::string qself = quoted(self);

    std::string out;
    out.reserve(text.size() + text.size() / 2);
    long next     = 1;       // the physical number of the next line written
    int  stmt     = 0;       // \x01S: every line is this .dil line
    bool in_dil   = false;   // some marker but \x01C is in force

    auto put = [&](size_t from, size_t to) {
        // One line of C++ (without its newline).
        if (stmt > 0 && !blank(text, from, to))
        {
            out += "#line " + std::to_string(stmt) + " " + qdil + "\n";
            ++next;
        }
        out.append(text, from, to - from);
        out += '\n';
        ++next;
    };

    size_t i = 0;
    const size_t n = text.size();
    while (i < n)
    {
        size_t eol    = text.find('\n', i);
        size_t end    = eol == std::string::npos ? n : eol;
        size_t marker = text.find('\x01', i);
        if (marker != std::string::npos && marker < end)
        {
            // Text before a marker on the same line is a line of its own: a
            // marker written mid-expression (an inlined block) breaks the
            // line there, which C++ does not mind.
            if (!blank(text, i, marker))
                put(i, marker);
            const char kind = marker + 1 < n ? text[marker + 1] : 'C';
            const int  num  = std::atoi(text.c_str() + marker + 2);
            if (kind == 'S')
            {
                stmt   = num;
                in_dil = true;
            }
            else if (kind == 'N')
            {
                stmt   = 0;
                in_dil = true;
                out += "#line " + std::to_string(num) + " " + qdil + "\n";
                ++next;
            }
            else if (in_dil)   // 'C'
            {
                stmt   = 0;
                in_dil = false;
                // The directive is on line `next`; the line after it is next + 1.
                out += "#line " + std::to_string(next + 1) + " " + qself + "\n";
                ++next;
            }
            i = eol == std::string::npos ? n : eol + 1;
            continue;
        }
        put(i, end);
        i = eol == std::string::npos ? n : eol + 1;
    }
    // The text did not end in a newline: neither should the result.
    if (!text.empty() && text.back() != '\n' && !out.empty() && out.back() == '\n')
        out.pop_back();
    return out;
}

std::string json_string(const std::string& s)
{
    std::string r = "\"";
    for (unsigned char ch : s)
    {
        switch (ch)
        {
        case '"':  r += "\\\""; break;
        case '\\': r += "\\\\"; break;
        case '\n': r += "\\n"; break;
        case '\r': r += "\\r"; break;
        case '\t': r += "\\t"; break;
        default:
            if (ch < 0x20)
            {
                char buf[8];
                std::snprintf(buf, sizeof buf, "\\u%04x", ch);
                r += buf;
            }
            else
                r += (char)ch;
        }
    }
    return r + "\"";
}

} // namespace dilc
