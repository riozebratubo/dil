// qt2dil - text and file helpers.
#include "qt2dil.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <fstream>
#include <sstream>
#include <system_error>

namespace qt2dil {

bool read_text(const fs::path& p, std::string& out)
{
    std::ifstream in(p, std::ios::binary);
    if (!in)
        return false;
    std::ostringstream ss;
    ss << in.rdbuf();
    out = ss.str();
    if (out.size() >= 3 && (unsigned char)out[0] == 0xEF && (unsigned char)out[1] == 0xBB &&
        (unsigned char)out[2] == 0xBF)
        out.erase(0, 3);
    return true;
}

bool write_text(const fs::path& p, const std::string& content)
{
    std::error_code ec;
    if (!p.parent_path().empty())
        fs::create_directories(p.parent_path(), ec);
    std::ofstream out(p, std::ios::binary | std::ios::trunc);
    if (!out)
        return false;
    out << content;
    return out.good();
}

std::string dil_names(const std::string& text)
{
    static const std::pair<const char*, const char*> kWords[] = {
        { "qsTr", "dTr" }, { "qsTrId", "dTr" }, { "qsTranslate", "dTranslate" },
        { "QT_TR_NOOP", "DT_NOOP" }, { "QT_TRANSLATE_NOOP", "DT_TRANSLATE_NOOP" },
        { "QtRendering", "DilRendering" }, { "qt_TexCoord0", "dil_TexCoord0" },
        { "qt_Matrix", "dil_Matrix" }, { "qt_Opacity", "dil_Opacity" },
        { "qt_Vertex", "dil_Vertex" }, { "qt_MultiTexCoord0", "dil_MultiTexCoord0" },
    };
    static const std::pair<const char*, const char*> kSysInfo[] = {
        { "productType", "productType" }, { "prettyProductName", "name" }, { "productVersion", "version" },
        { "currentCpuArchitecture", "arch" }, { "machineHostName", "hostName" }, { "machineUniqueId", "machineId" },
    };
    const auto word = [](char c) { return std::isalnum((unsigned char)c) || c == '_'; };
    std::string out;
    out.reserve(text.size());
    for (size_t i = 0; i < text.size();)
    {
        if (!word(text[i]))
        {
            out += text[i++];
            continue;
        }
        size_t end = i;
        while (end < text.size() && word(text[end]))
            ++end;
        std::string w = text.substr(i, end - i);
        i             = end;
        if (w == "Qt" && (text.compare(i, 1, ".") == 0 || text.compare(i, 2, "::") == 0))
            w = "Dil";
        else if (w == "QSysInfo" && text.compare(i, 1, ".") == 0)
        {
            for (const auto& s : kSysInfo)
            {
                const size_t len = std::strlen(s.first);
                if (text.compare(i + 1, len, s.first) == 0 && (i + 1 + len >= text.size() || !word(text[i + 1 + len])))
                {
                    w = std::string("Dil.platform.") + s.second;
                    i += 1 + len;
                    break;
                }
            }
        }
        else
            for (const auto& k : kWords)
                if (w == k.first)
                {
                    w = k.second;
                    break;
                }
        out += w;
    }
    return out;
}

bool copy_file_to(const fs::path& from, const fs::path& to)
{
    std::error_code ec;
    if (!to.parent_path().empty())
        fs::create_directories(to.parent_path(), ec);
    fs::copy_file(from, to, fs::copy_options::overwrite_existing, ec);
    return !ec;
}

std::string trim(const std::string& s)
{
    size_t b = 0, e = s.size();
    while (b < e && std::isspace((unsigned char)s[b]))
        ++b;
    while (e > b && std::isspace((unsigned char)s[e - 1]))
        --e;
    return s.substr(b, e - b);
}

std::string lower(const std::string& s)
{
    std::string o = s;
    for (char& c : o)
        c = (char)std::tolower((unsigned char)c);
    return o;
}

bool starts_with(const std::string& s, const std::string& p)
{
    return s.size() >= p.size() && s.compare(0, p.size(), p) == 0;
}

bool ends_with(const std::string& s, const std::string& p)
{
    return s.size() >= p.size() && s.compare(s.size() - p.size(), p.size(), p) == 0;
}

std::vector<std::string> split_lines(const std::string& s)
{
    std::vector<std::string> out;
    size_t                   b = 0;
    while (b <= s.size())
    {
        size_t e = s.find('\n', b);
        if (e == std::string::npos)
        {
            if (b < s.size())
                out.push_back(s.substr(b));
            break;
        }
        size_t end = e;
        if (end > b && s[end - 1] == '\r')
            --end;
        out.push_back(s.substr(b, end - b));
        b = e + 1;
    }
    return out;
}

std::vector<std::string> split(const std::string& s, char sep)
{
    std::vector<std::string> out;
    size_t                   b = 0;
    for (;;)
    {
        const size_t e = s.find(sep, b);
        if (e == std::string::npos)
        {
            out.push_back(s.substr(b));
            return out;
        }
        out.push_back(s.substr(b, e - b));
        b = e + 1;
    }
}

std::string join(const std::vector<std::string>& v, const std::string& sep)
{
    std::string o;
    for (size_t i = 0; i < v.size(); ++i)
    {
        if (i)
            o += sep;
        o += v[i];
    }
    return o;
}

std::string replace_all(std::string s, const std::string& from, const std::string& to)
{
    if (from.empty())
        return s;
    size_t at = 0;
    while ((at = s.find(from, at)) != std::string::npos)
    {
        s.replace(at, from.size(), to);
        at += to.size();
    }
    return s;
}

std::string snake_case(const std::string& camel)
{
    std::string out;
    for (size_t i = 0; i < camel.size(); ++i)
    {
        const char c = camel[i];
        if (c == '-' || c == ' ')
        {
            out += '_';
            continue;
        }
        if (std::isupper((unsigned char)c))
        {
            const bool prev_lower = i > 0 && (std::islower((unsigned char)camel[i - 1]) ||
                                              std::isdigit((unsigned char)camel[i - 1]));
            const bool next_lower = i + 1 < camel.size() && std::islower((unsigned char)camel[i + 1]) &&
                                    i > 0 && std::isupper((unsigned char)camel[i - 1]);
            if (i > 0 && (prev_lower || next_lower) && out.back() != '_')
                out += '_';
            out += (char)std::tolower((unsigned char)c);
        }
        else
            out += c;
    }
    return out;
}

std::string pascal_case(const std::string& s)
{
    std::string out;
    bool        up = true;
    for (const char c : s)
    {
        if (c == '_' || c == '-' || c == ' ' || c == '.')
        {
            up = true;
            continue;
        }
        out += up ? (char)std::toupper((unsigned char)c) : c;
        up = false;
    }
    return out;
}

std::string gen(const fs::path& p)
{
    return p.lexically_normal().generic_string();
}

std::string rel_to(const fs::path& p, const fs::path& base)
{
    std::error_code ec;
    const fs::path  a = fs::weakly_canonical(p, ec);
    const fs::path  b = fs::weakly_canonical(base, ec);
    if (a.root_name() != b.root_name())
        return a.generic_string();
    const fs::path r = a.lexically_relative(b);
    return r.empty() ? "." : r.generic_string();
}

std::string json_quote(const std::string& s)
{
    std::string o = "\"";
    for (const char c : s)
    {
        switch (c)
        {
        case '"':  o += "\\\""; break;
        case '\\': o += "\\\\"; break;
        case '\n': o += "\\n"; break;
        case '\r': o += "\\r"; break;
        case '\t': o += "\\t"; break;
        default:
            if ((unsigned char)c < 0x20)
            {
                char buf[8];
                std::snprintf(buf, sizeof buf, "\\u%04x", (unsigned)(unsigned char)c);
                o += buf;
            }
            else
                o += c;
        }
    }
    return o + "\"";
}

} // namespace qt2dil
