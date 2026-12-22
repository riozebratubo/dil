// Runs cases.txt against dil::doc::css. The format is at the top of that file.
#include "dil/doc/dil_style.h"

#include <cstdio>
#include <fstream>
#include <iterator>
#include <sstream>
#include <string>

using namespace dil::doc;

namespace {

std::string num(float v)
{
    char b[32];
    std::snprintf(b, sizeof b, "%.2f", v);
    std::string s = b;
    while (s.back() == '0')
        s.pop_back();
    if (s.back() == '.')
        s.pop_back();
    return s;
}

std::string len(const css::Length& l)
{
    return l.is_auto ? "auto" : num(l.value) + (l.percent ? "%" : "");
}

std::string color(uint32_t c)
{
    char b[16];
    std::snprintf(b, sizeof b, "%02x%02x%02x%02x", c & 255, (c >> 8) & 255, (c >> 16) & 255, c >> 24);
    return b;
}

std::string border(const css::Style& s, int side)
{
    static const char* const styles[] = { "none", "solid", "dashed", "dotted", "double" };
    if (s.border_width[side] == 0)
        return "0";
    return num(s.border_width[side]) + " " + styles[(int)s.border_style[side]] + " " + color(s.border_color[side]);
}

std::string property(const css::Style& s, const std::string& name)
{
    using namespace css;
    static const char* const displays[] = { "inline", "block", "list-item", "none", "table", "row-group", "row",
                                            "cell", "caption", "column", "column-group" };
    static const char* const aligns[] = { "start", "left", "right", "center", "justify" };
    static const char* const valigns[] = { "baseline", "sub", "super", "top", "middle", "bottom" };
    static const char* const spaces[] = { "normal", "nowrap", "pre", "pre-wrap", "pre-line" };
    static const char* const transforms[] = { "none", "capitalize", "uppercase", "lowercase" };
    static const char* const lists[] = { "disc", "circle", "square", "decimal", "lower-alpha", "upper-alpha",
                                         "lower-roman", "upper-roman", "none" };
    static const char* const breaks[] = { "auto", "always", "avoid" };

    if (name == "display")      return displays[(int)s.display];
    if (name == "size")         return num(s.font_size);
    if (name == "weight")       return std::to_string(s.weight);
    if (name == "italic")       return s.italic ? "1" : "0";
    if (name == "smallcaps")    return s.small_caps ? "1" : "0";
    if (name == "visible")      return s.visible ? "1" : "0";
    if (name == "family")       return s.family;
    if (name == "color")        return color(s.color);
    if (name == "bg")           return s.has_background ? color(s.background) : "none";
    if (name == "mt")           return len(s.margin[kTop]);
    if (name == "mr")           return len(s.margin[kRight]);
    if (name == "mb")           return len(s.margin[kBottom]);
    if (name == "ml")           return len(s.margin[kLeft]);
    if (name == "pl")           return len(s.padding[kLeft]);
    if (name == "width")        return len(s.width);
    if (name == "height")       return len(s.height);
    if (name == "indent")       return len(s.text_indent);
    if (name == "align")        return aligns[(int)s.align];
    if (name == "valign")       return valigns[(int)s.valign];
    if (name == "ws")           return spaces[(int)s.white_space];
    if (name == "transform")    return transforms[(int)s.transform];
    if (name == "list")         return lists[(int)s.list_type];
    if (name == "ls")           return num(s.letter_spacing);
    if (name == "wordspacing")  return num(s.word_spacing);
    if (name == "spacing")      return num(s.border_spacing);
    if (name == "before")       return breaks[(int)s.break_before];
    if (name == "after")        return breaks[(int)s.break_after];
    if (name == "inside")       return breaks[(int)s.break_inside];
    if (name == "btop")         return border(s, kTop);
    if (name == "bbottom")      return border(s, kBottom);
    if (name == "bleft")        return border(s, kLeft);
    if (name == "lines")
        return std::string(s.lines & kUnderline ? "u" : "") + (s.lines & kLineThrough ? "l" : "")
            + (s.lines & kOverline ? "o" : "");
    return "?" + name;
}

std::string trim(const std::string& s)
{
    const size_t a = s.find_first_not_of(' '), b = s.find_last_not_of(' ');
    return a == std::string::npos ? std::string() : s.substr(a, b - a + 1);
}

// Inputs that would recurse, loop or go quadratic in a careless reader. They
// only have to finish.
void hostile()
{
    const auto repeat = [](const char* s, int n) {
        std::string out;
        for (int i = 0; i < n; ++i)
            out += s;
        return out;
    };
    const std::string deep = repeat("<div>", 3000) + "<b>x</b>";
    const std::string wide = repeat("<i></i><b></b>", 20000);
    const std::string inputs[] = {
        "<style>" + repeat("{", 100000) + "</style><p>x",
        "<style>p{a:" + repeat("(", 100000) + "}</style><p style='" + repeat("[", 100000) + "'>x",
        "<style>" + repeat(":not(", 5000) + "p" + repeat(")", 5000) + "{margin:1px}</style><p>x",
        "<style>" + repeat("div ", 200) + "q{margin:1px} " + repeat("div ~ ", 50) + "b{margin:1px}</style>" + deep,
        "<style>i:nth-of-type(2n){margin:1px} b:nth-last-child(3){margin:1px} i ~ i ~ q{margin:1px}</style>" + wide,
        "<style>@media screen{" + repeat("@media screen{", 1000) + "p{margin:1px}</style><p>x",
        "<style>\\ @ # <!-- --> \"unclosed\n url( 'a' ) url(a b) /* never closed</style><p style='margin:1e999999px;width:-0'>x",
    };
    for (const std::string& in : inputs)
    {
        const html::Dom dom = html::parse(in.data(), in.data() + in.size());
        css::compute(dom, css::Env());
    }
    // Every byte in every place, a fixed pseudo-random walk.
    uint32_t seed = 1;
    const char alphabet[] = "abp{}[]()<>:;,.#*+~=|^$!@%-_\\\"' \n0123456789/emnot\xc3\xa9";
    for (int round = 0; round < 3000; ++round)
    {
        std::string junk;
        for (int i = 0; i < 120; ++i)
        {
            seed = seed * 1103515245u + 12345u;
            junk += alphabet[(seed >> 16) % (sizeof alphabet - 1)];
        }
        const std::string in = "<style>" + junk + "</style><p class=a style='" + junk + "'><b>x</b></p>";
        const html::Dom dom = html::parse(in.data(), in.data() + in.size());
        css::compute(dom, css::Env());
    }
}

struct Case
{
    std::string name, markup;
    std::vector<std::string> expect;
};

} // namespace

int main(int argc, char** argv)
{
    const char* path = argc > 1 ? argv[1] : "cases.txt";
    std::ifstream file(path, std::ios::binary);
    if (!file)
    {
        std::printf("cannot read %s\n", path);
        return 2;
    }

    std::vector<Case> cases;
    std::string line;
    bool expecting = false;
    while (std::getline(file, line))
    {
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        if (line.rfind("== ", 0) == 0)
        {
            cases.push_back({ line.substr(3), {}, {} });
            expecting = false;
        }
        else if (cases.empty())
            continue;
        else if (line == "--")
            expecting = true;
        else if (!expecting)
            cases.back().markup += line + "\n";
        else if (!line.empty())
            cases.back().expect.push_back(line);
    }

    int checked = 0, failed = 0;
    for (const Case& c : cases)
    {
        const html::Dom dom = html::parse(c.markup.data(), c.markup.data() + c.markup.size());
        const std::vector<css::Style> styles = css::compute(dom, css::Env());
        for (const std::string& e : c.expect)
        {
            const size_t colon = e.find(':');
            const std::string id = e.substr(0, colon);
            int node = -1;
            for (size_t i = 0; i < dom.nodes.size(); ++i)
                if (const std::string* have = dom.nodes[i].attr("id"))
                    if (*have == id)
                        node = (int)i;
            std::stringstream rest(e.substr(colon + 1));
            std::string pair;
            while (std::getline(rest, pair, ';'))
            {
                const size_t eq = pair.find('=');
                const std::string name = trim(pair.substr(0, eq)), want = trim(pair.substr(eq + 1));
                const std::string got = node < 0 ? "<no element>" : property(styles[(size_t)node], name);
                ++checked;
                if (got != want)
                {
                    ++failed;
                    std::printf("%s: %s %s: want \"%s\", got \"%s\"\n", c.name.c_str(), id.c_str(), name.c_str(),
                                want.c_str(), got.c_str());
                }
            }
        }
    }
    hostile();
    std::printf("%zu cases, %d values checked, %d failed\n", cases.size(), checked, failed);
    return failed || cases.empty() ? 1 : 0;
}
