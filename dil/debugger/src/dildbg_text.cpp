// DILdbg's text side -- see dildbg_text.h.
#include "dil/debugger/src/dildbg_text.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <filesystem>

namespace fs = std::filesystem;

namespace dildbg {

namespace {

constexpr uint32_t rgb(uint32_t rrggbb)
{
    // 0xRRGGBB -> 0xAABBGGRR, opaque.
    return 0xFF000000u | ((rrggbb & 0xFF) << 16) | (rrggbb & 0xFF00) | ((rrggbb >> 16) & 0xFF);
}

bool is_word(const std::string& w, std::initializer_list<const char*> set)
{
    for (const char* s : set)
        if (w == s)
            return true;
    return false;
}

bool dil_keyword(const std::string& w)
{
    return is_word(w, { "property", "readonly", "required", "default", "signal", "function", "native", "import",
                        "global", "struct", "enum", "let", "var", "if", "else", "for", "in", "while", "return",
                        "break", "continue", "true", "false", "null", "reads", "notify", "key", "when", "alias",
                        "persist", "bind", "object", "element", "type", "class", "header", "read", "write",
                        "switch", "case", "states", "transitions", "animate", "on", "this", "self", "parent",
                        "undefined", "typeof", "new" });
}

bool dil_type(const std::string& w)
{
    return is_word(w, { "int", "real", "bool", "string", "color", "list", "map", "point", "size", "rect", "font",
                        "image", "model", "tree", "table", "var", "void", "date", "url" });
}

bool cpp_keyword(const std::string& w)
{
    return is_word(w, { "auto", "break", "case", "class", "const", "constexpr", "continue", "default", "delete",
                        "do", "else", "enum", "explicit", "false", "for", "goto", "if", "inline", "namespace",
                        "new", "nullptr", "operator", "override", "private", "protected", "public", "return",
                        "sizeof", "static", "static_cast", "reinterpret_cast", "const_cast", "struct", "switch",
                        "template", "this", "true", "typedef", "typename", "union", "using", "virtual", "while",
                        "#include", "#pragma", "#define", "#if", "#ifdef", "#ifndef", "#endif", "#else",
                        "#elif", "#line", "[[maybe_unused]]" });
}

bool cpp_type(const std::string& w)
{
    return is_word(w, { "bool", "char", "double", "float", "int", "long", "short", "signed", "unsigned", "void",
                        "size_t", "int8_t", "int16_t", "int32_t", "int64_t", "uint8_t", "uint16_t", "uint32_t",
                        "uint64_t", "std" });
}

// Byte offsets within a line -> code point offsets, which CodeView slices by.
int cp_index(const std::string& s, size_t byte)
{
    int n = 0;
    for (size_t i = 0; i < byte && i < s.size(); ++i)
        if (((unsigned char)s[i] & 0xC0) != 0x80)
            ++n;
    return n;
}

std::string expand_tabs(const std::string& s)
{
    if (s.find('\t') == std::string::npos)
        return s;
    std::string out;
    int         col = 0;
    for (char c : s)
    {
        if (c == '\t')
        {
            const int n = 4 - col % 4;
            out.append((size_t)n, ' ');
            col += n;
            continue;
        }
        out += c;
        if (((unsigned char)c & 0xC0) != 0x80)
            ++col;
    }
    return out;
}

struct Spanner
{
    Line& line;
    void add(size_t from, size_t to, uint32_t color)
    {
        if (to <= from)
            return;
        Span s;
        s.start  = cp_index(line.text, from);
        s.length = cp_index(line.text, to) - s.start;
        s.color  = color;
        if (s.length > 0)
            line.spans.push_back(s);
    }
};

} // namespace

Palette Palette::dark()
{
    Palette p;
    p.keyword     = rgb(0xC586C0);
    p.type        = rgb(0x4EC9B0);
    p.element     = rgb(0x4FC1FF);
    p.property    = rgb(0x9CDCFE);
    p.handler     = rgb(0xDCDCAA);
    p.string      = rgb(0xCE9178);
    p.number      = rgb(0xB5CEA8);
    p.comment     = rgb(0x6A9955);
    p.native_code = rgb(0xD7BA7D);
    return p;
}

Palette Palette::light()
{
    Palette p;
    p.keyword     = rgb(0xAF00DB);
    p.type        = rgb(0x267F99);
    p.element     = rgb(0x0070C1);
    p.property    = rgb(0x001080);
    p.handler     = rgb(0x795E26);
    p.string      = rgb(0xA31515);
    p.number      = rgb(0x098658);
    p.comment     = rgb(0x008000);
    p.native_code = rgb(0x795E26);
    return p;
}

std::vector<Line> colour(const std::string& text, const std::string& language, const Palette& p)
{
    std::vector<Line> lines;
    const bool        dil = language == "dil" || language == "req" || language == "qry";

    // Split, expanding tabs; \r\n and \r end lines too.
    {
        std::string cur;
        for (size_t i = 0; i < text.size(); ++i)
        {
            const char c = text[i];
            if (c == '\r' || c == '\n')
            {
                lines.push_back({ expand_tabs(cur), {} });
                cur.clear();
                if (c == '\r' && i + 1 < text.size() && text[i + 1] == '\n')
                    ++i;
                continue;
            }
            cur += c;
        }
        if (!cur.empty() || lines.empty())
            lines.push_back({ expand_tabs(cur), {} });
    }

    bool in_block_comment = false;
    for (Line& ln : lines)
    {
        Spanner           sp{ ln };
        const std::string& s = ln.text;
        size_t            i = 0;
        const size_t      n = s.size();
        if (in_block_comment)
        {
            const size_t end = s.find("*/");
            if (end == std::string::npos)
            {
                sp.add(0, n, p.comment);
                continue;
            }
            sp.add(0, end + 2, p.comment);
            i                = end + 2;
            in_block_comment = false;
        }
        while (i < n)
        {
            const char c = s[i];
            if (c == '/' && i + 1 < n && s[i + 1] == '/')
            {
                sp.add(i, n, p.comment);
                break;
            }
            if (c == '/' && i + 1 < n && s[i + 1] == '*')
            {
                const size_t end = s.find("*/", i + 2);
                if (end == std::string::npos)
                {
                    sp.add(i, n, p.comment);
                    in_block_comment = true;
                    break;
                }
                sp.add(i, end + 2, p.comment);
                i = end + 2;
                continue;
            }
            if (c == '"' || c == '\'' || (c == '`' && dil))
            {
                size_t j = i + 1;
                while (j < n && s[j] != c)
                    j += s[j] == '\\' ? 2 : 1;
                j = std::min(n, j + 1);
                sp.add(i, j, p.string);
                i = j;
                continue;
            }
            if (std::isdigit((unsigned char)c) ||
                (c == '.' && i + 1 < n && std::isdigit((unsigned char)s[i + 1])))
            {
                size_t j = i + 1;
                while (j < n && (std::isalnum((unsigned char)s[j]) || s[j] == '.' || s[j] == '%'))
                    ++j;
                sp.add(i, j, p.number);
                i = j;
                continue;
            }
            if (std::isalpha((unsigned char)c) || c == '_' || (c == '#' && !dil))
            {
                size_t j = i + 1;
                while (j < n && (std::isalnum((unsigned char)s[j]) || s[j] == '_'))
                    ++j;
                const std::string w = s.substr(i, j - i);
                // What follows, past spaces: a ':' makes a DIL word a property.
                size_t k = j;
                while (k < n && s[k] == ' ')
                    ++k;
                const bool colon = k < n && s[k] == ':' && !(k + 1 < n && s[k + 1] == ':');
                uint32_t   col   = 0;
                if (dil)
                {
                    if (dil_keyword(w))
                        col = p.keyword;
                    else if (dil_type(w))
                        col = p.type;
                    else if (w.size() > 2 && w[0] == 'o' && w[1] == 'n' && std::isupper((unsigned char)w[2]))
                        col = p.handler;
                    else if (std::isupper((unsigned char)w[0]))
                        col = p.element;
                    else if (colon)
                        col = p.property;
                }
                else
                {
                    if (cpp_keyword(w))
                        col = p.keyword;
                    else if (cpp_type(w))
                        col = p.type;
                    else if (std::isupper((unsigned char)w[0]) && w.size() > 1)
                        col = p.element;
                }
                if (col)
                    sp.add(i, j, col);
                i = j;
                continue;
            }
            ++i;
        }
    }
    return lines;
}

bool read_file(const std::string& path, std::string& out)
{
    out.clear();
#if defined(_WIN32)
    FILE* f = _wfopen(fs::u8path(path).c_str(), L"rb");
#else
    FILE* f = std::fopen(path.c_str(), "rb");
#endif
    if (!f)
        return false;
    char   buf[65536];
    size_t got;
    while ((got = std::fread(buf, 1, sizeof buf, f)) > 0)
        out.append(buf, got);
    std::fclose(f);
    if (out.size() >= 3 && (unsigned char)out[0] == 0xEF && (unsigned char)out[1] == 0xBB &&
        (unsigned char)out[2] == 0xBF)
        out.erase(0, 3);
    return true;
}

std::string norm_path(const std::string& path)
{
    std::string s = path;
    std::replace(s.begin(), s.end(), '\\', '/');
    while (s.size() > 1 && s.back() == '/' && !(s.size() == 3 && s[1] == ':'))
        s.pop_back();
    if (s.size() >= 2 && s[1] == ':')
        s[0] = (char)std::toupper((unsigned char)s[0]);
    return s;
}

std::string file_name(const std::string& path)
{
    const std::string s     = norm_path(path);
    const size_t      slash = s.find_last_of('/');
    return slash == std::string::npos ? s : s.substr(slash + 1);
}

std::string extension(const std::string& path)
{
    const std::string n   = file_name(path);
    const size_t      dot = n.find_last_of('.');
    std::string       e   = dot == std::string::npos ? std::string() : n.substr(dot + 1);
    for (char& c : e)
        c = (char)std::tolower((unsigned char)c);
    return e;
}

std::string parent_dir(const std::string& path)
{
    const std::string s     = norm_path(path);
    const size_t      slash = s.find_last_of('/');
    return slash == std::string::npos ? std::string() : s.substr(0, slash);
}

bool exists(const std::string& path)
{
    std::error_code ec;
    return fs::exists(fs::u8path(path), ec);
}

bool is_dir(const std::string& path)
{
    std::error_code ec;
    return fs::is_directory(fs::u8path(path), ec);
}

namespace {

bool shown_file(const std::string& name)
{
    const std::string e = extension(name);
    return e == "dil" || e == "req" || e == "qry" || e == "cpp" || e == "h" || e == "hpp" || e == "c" ||
           e == "json" || e == "xml" || e == "md" || e == "txt" || e == "cmake" || name == "CMakeLists.txt";
}

bool skipped_dir(const std::string& name)
{
    return name.empty() || name[0] == '.' || name == "build" || name == "out" || name == "gen" ||
           name == "node_modules" || name == "third_party";
}

void walk(const fs::path& dir, FileEntry& into, int depth)
{
    std::error_code ec;
    std::vector<FileEntry> dirs, files;
    for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec))
    {
        const fs::path    p    = it->path();
        const std::string name = p.filename().u8string();
        // Its own error code: a broken link's status() set the walk's, which
        // ended the listing there (review 2026-11-21).
        std::error_code entry_ec;
        if (it->is_directory(entry_ec))
        {
            if (skipped_dir(name) || depth > 8)
                continue;
            FileEntry d;
            d.name   = name;
            d.path   = norm_path(p.u8string());
            d.is_dir = true;
            walk(p, d, depth + 1);
            if (!d.children.empty())
                dirs.push_back(std::move(d));
        }
        else if (shown_file(name))
        {
            FileEntry f;
            f.name = name;
            f.path = norm_path(p.u8string());
            files.push_back(std::move(f));
        }
    }
    auto by_name = [](const FileEntry& a, const FileEntry& b) { return a.name < b.name; };
    std::sort(dirs.begin(), dirs.end(), by_name);
    std::sort(files.begin(), files.end(), by_name);
    // The .dil files first among a folder's files: they are what is debugged.
    std::stable_sort(files.begin(), files.end(), [](const FileEntry& a, const FileEntry& b) {
        return (extension(a.name) == "dil") > (extension(b.name) == "dil");
    });
    for (auto& d : dirs)
        into.children.push_back(std::move(d));
    for (auto& f : files)
        into.children.push_back(std::move(f));
}

} // namespace

FileEntry list_project(const std::string& dir)
{
    FileEntry root;
    root.name   = file_name(dir);
    root.path   = norm_path(dir);
    root.is_dir = true;
    walk(fs::u8path(dir), root, 0);
    return root;
}

} // namespace dildbg
