// dil::doc's model against expected.txt: the positions of the old engine's
// record (tests/snapshots/doc/positions), with what was changed on purpose.
//
//   flow_test <cases.txt> <expected.txt>            compare
//   flow_test <cases.txt> <expected.txt> --write    record
//   flow_test --hostile
//   flow_test --records <tests/snapshots/doc>       block positions of every
//                                                   recorded chapter against
//                                                   the old engine's
#include "dil/doc/dil_flow.h"

#include <stdio.h>
#include <stdlib.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <set>
#include <sstream>

namespace fs = std::filesystem;
namespace doc = dil::doc;

namespace {

std::string read(const fs::path& path)
{
    std::ifstream f(path, std::ios::binary);
    std::ostringstream s;
    s << f.rdbuf();
    return s.str();
}

std::vector<std::string> lines_of(const std::string& text)
{
    std::vector<std::string> out;
    std::istringstream in(text);
    std::string line;
    while (std::getline(in, line))
    {
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        out.push_back(line);
    }
    return out;
}

// \n \t \r \\ \uXXXX and \UXXXXXXXX.
std::string unescape(const std::string& in)
{
    std::string out;
    for (size_t i = 0; i < in.size(); ++i)
    {
        if (in[i] != '\\' || i + 1 >= in.size())
        {
            out += in[i];
            continue;
        }
        const char c = in[++i];
        if (c == 'n') out += '\n';
        else if (c == 't') out += '\t';
        else if (c == 'r') out += '\r';
        else if (c == 'u' || c == 'U')
        {
            const size_t n = c == 'u' ? 4 : 8;
            doc::html::append_utf8(out, (uint32_t)strtoul(in.substr(i + 1, n).c_str(), nullptr, 16));
            i += n;
        }
        else out += c;
    }
    return out;
}

doc::flow::Flow build(const std::string& html)
{
    const doc::html::Dom dom = doc::html::parse(html.data(), html.data() + html.size());
    return doc::flow::build(dom, doc::css::compute(dom, {}));
}

// Every id="..." and name="..." of the markup, in order, once each.
std::vector<std::string> anchors_of(const std::string& html)
{
    std::vector<std::string> out;
    std::set<std::string> seen;
    for (const char* key : { " id=\"", " name=\"" })
        for (size_t at = html.find(key); at != std::string::npos; at = html.find(key, at + 1))
        {
            const size_t a = at + std::string(key).size(), b = html.find('"', a);
            if (b == std::string::npos)
                break;
            const std::string name = html.substr(a, b - a);
            if (seen.insert(name).second)
                out.push_back(name);
        }
    return out;
}

std::string describe(const std::string& name, const std::string& html)
{
    const doc::flow::Flow flow = build(html);
    std::string out = "C " + name + "\nD " + std::to_string(flow.length) + "\n";
    for (const doc::flow::Block& b : flow.blocks)
    {
        out += "B " + std::to_string(b.pos) + " " + std::to_string(b.len);
        int start = 0, at = 0;
        std::string pictures;
        for (char32_t c : b.text)
        {
            if (c == doc::flow::kPicture)
                pictures += " I" + std::to_string(at);
            at += c > 0xFFFF ? 2 : 1;
            if (c == doc::flow::kLineBreak)
            {
                out += " L" + std::to_string(start) + "+" + std::to_string(at - start);
                start = at;
            }
        }
        out += " L" + std::to_string(start) + "+" + std::to_string(at - start) + pictures + "\n";
    }
    for (const std::string& anchor : anchors_of(html))
    {
        const auto it = flow.anchors.find(anchor);
        out += "A " + anchor + " " + std::to_string(it == flow.anchors.end() ? -1 : it->second) + "\n";
    }
    return out;
}

// The cases of a record, by name, in order.
std::vector<std::pair<std::string, std::string>> split(const std::string& record)
{
    std::vector<std::pair<std::string, std::string>> out;
    for (const std::string& line : lines_of(record))
    {
        if (line.rfind("C ", 0) == 0)
            out.push_back({ line.substr(2), {} });
        else if (!out.empty())
            out.back().second += line + "\n";
    }
    return out;
}

int cases(const fs::path& in, const fs::path& expected, bool write)
{
    std::string got;
    for (const std::string& line : lines_of(read(in)))
    {
        const size_t tab = line.find('\t');
        if (line.empty() || line[0] == '#' || tab == std::string::npos)
            continue;
        got += describe(line.substr(0, tab), unescape(line.substr(tab + 1)));
    }
    if (write)
    {
        std::ofstream(expected, std::ios::binary) << got;
        return 0;
    }
    const auto want = split(read(expected));
    const auto have = split(got);
    int failed = 0;
    for (size_t i = 0; i < have.size(); ++i)
        if (i >= want.size() || want[i] != have[i])
        {
            ++failed;
            printf("FAIL %s\n%s", have[i].first.c_str(), have[i].second.c_str());
        }
    printf("%zu cases, %d failed\n", have.size(), failed);
    return failed || have.size() != want.size() ? 1 : 0;
}

// Inputs made to hurt: nothing to compare with, they must only come through.
int hostile()
{
    std::string deep, tables, wide = "<table>", ragged = "<table><tr>", comments = "<p></p>";
    for (int i = 0; i < 100000; ++i)
        deep += "<div>";
    deep += "x";
    for (int i = 0; i < 500; ++i)
        tables += "<table><tr><td>";
    for (int i = 0; i < 3000; ++i)
        wide += "<tr><td colspan=1000000 rowspan=0>a";
    for (int i = 0; i < 3000; ++i)
        ragged += "<td>a";
    for (int i = 0; i < 3000; ++i)
        ragged += "<tr><td>b";
    for (int i = 0; i < 100000; ++i)
        comments += "<!---->\n";
    const std::string numbers = "<ol start=99999999999999999999 reversed><li value=-99999999999999999999>a<li>b</ol>";
    int failed = 0;
    for (const std::string& html : { deep, tables, wide, ragged, comments, numbers,
                                     std::string("</table><td>x<caption>y</li></ol>") })
    {
        const doc::flow::Flow flow = build(html);
        int length = 0;
        for (const doc::flow::Block& b : flow.blocks)
            length += b.len;
        failed += length != flow.length;
        printf("hostile: %zu blocks, length %d\n", flow.blocks.size(), flow.length);
    }
    return failed ? 1 : 0;
}

// "B pos len" of each block and the length, in position order.
std::vector<std::string> blocks_of(const std::string& record)
{
    std::vector<std::string> out;
    for (const std::string& line : lines_of(record))
        if (line.rfind("B ", 0) == 0)
        {
            std::istringstream s(line);
            std::string b, pos, len;
            s >> b >> pos >> len;
            out.push_back(pos + " " + len);
        }
    return out;
}

// The blocks of one chapter with their text, to read a difference.
int show(const fs::path& file, size_t from, size_t count)
{
    const doc::flow::Flow flow = build(read(file));
    for (size_t i = from; i < flow.blocks.size() && i < from + count; ++i)
    {
        const doc::flow::Block& b = flow.blocks[i];
        std::string text;
        for (char32_t c : b.text)
            if (c >= 32 && c < 127)
                text += (char)c;
            else
            {
                char code[16];
                snprintf(code, sizeof code, "{%X}", (unsigned)c);
                text += code;
            }
        printf("%zu: %d %d |%s|\n", i, b.pos, b.len, text.c_str());
    }
    return 0;
}

int records(const fs::path& root)
{
    std::vector<fs::path> files;
    for (const char* group : { "samples", "probes", "books", "books-local" })
        if (fs::is_directory(root / group))
            for (const fs::directory_entry& e : fs::recursive_directory_iterator(root / group))
            {
                const std::string ext = e.path().extension().string();
                if (ext == ".html" || ext == ".xhtml")
                    files.push_back(e.path());
            }
    std::sort(files.begin(), files.end());
    int differ = 0;
    for (const fs::path& file : files)
    {
        const fs::path rel = fs::relative(file, root);
        const fs::path record = root / "expected" / rel.parent_path() / (file.stem().string() + ".a.txt");
        const std::vector<std::string> want = blocks_of(read(record));
        const doc::flow::Flow flow = build(read(file));
        std::vector<std::string> have;
        for (const doc::flow::Block& b : flow.blocks)
            have.push_back(std::to_string(b.pos) + " " + std::to_string(b.len));
        if (want == have)
            continue;
        ++differ;
        size_t i = 0;
        while (i < want.size() && i < have.size() && want[i] == have[i])
            ++i;
        printf("%s: %zu blocks, was %zu; first at %zu: '%s', was '%s'; length %d\n", rel.generic_string().c_str(),
               have.size(), want.size(), i, i < have.size() ? have[i].c_str() : "-",
               i < want.size() ? want[i].c_str() : "-", flow.length);
    }
    printf("%zu chapters, %d differ\n", files.size(), differ);
    return 0;
}

} // namespace

int main(int argc, char** argv)
{
    if (argc == 2 && std::string(argv[1]) == "--hostile")
        return hostile();
    if (argc == 3 && std::string(argv[1]) == "--records")
        return records(argv[2]);
    if (argc == 5 && std::string(argv[1]) == "--show")
        return show(argv[2], (size_t)atoi(argv[3]), (size_t)atoi(argv[4]));
    if (argc >= 3)
        return cases(argv[1], argv[2], argc > 3 && std::string(argv[3]) == "--write");
    printf("usage: flow_test <cases.txt> <expected.txt> [--write] | --records <dir>\n");
    return 2;
}
