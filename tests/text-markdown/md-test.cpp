// dil::rich::markdown_to_markup and the parser's <a href> / relative size
// runs: Markdown in, the markup subset out, then parsed into the plain string
// and runs a Text lays out. Run by md-test.ps1.

#include <chrono>
#include <cstdio>
#include <string>
#include <vector>

#include "dil/runtime/dil_rich.h"

static int g_checks = 0, g_failed = 0;

static void check(bool ok, const std::string& what)
{
    ++g_checks;
    if (!ok)
    {
        ++g_failed;
        std::printf("FAIL %s\n", what.c_str());
    }
}

static std::string md(const std::string& s) { return dil::rich::markdown_to_markup(s.data(), s.data() + s.size()); }

static void same(const std::string& got, const std::string& want, const std::string& what)
{
    check(got == want, what + "\n      got  [" + got + "]\n      want [" + want + "]");
}

struct Parsed
{
    std::string                  plain;
    std::vector<dil::rich::Run>  runs;
    std::vector<std::string>     links;
};

static Parsed parse(const std::string& markup)
{
    Parsed p;
    dil::rich::parse(markup.data(), markup.data() + markup.size(), p.plain, p.runs, &p.links);
    return p;
}

int main()
{
    // Blocks.
    same(md("# Title"), "<b><font size=\"+3\">Title</font></b>", "h1 is bold and three steps up");
    same(md("### Small"), "<b><font size=\"+1\">Small</font></b>", "h3 one step up");
    same(md("#### Four"), "<b>Four</b>", "h4 only bold");
    same(md("#nospace"), "#nospace", "no space after # is a paragraph");
    same(md("one\ntwo"), "one two", "lines of a paragraph join with a space");
    same(md("one\n\ntwo"), "one\n\ntwo", "a blank line separates paragraphs");
    same(md("one  \ntwo"), "one<br>two", "two trailing spaces break the line");
    same(md("- a\n- b"), "  \xe2\x80\xa2 a\n  \xe2\x80\xa2 b", "a bullet list");
    same(md("1. a\n2. b"), "  1. a\n  2. b", "an ordered list");
    same(md("- a\n  - b"), "  \xe2\x80\xa2 a\n    \xe2\x80\xa2 b", "a nested list indents");
    same(md("> quoted"), "    <i>quoted</i>", "a quote is italic and indented");
    same(md("```\nx < 1\n  y\n```"), "x &lt; 1\n  y", "fenced code line for line, escaped");
    same(md("a\n\n---\n\nb"), "a\n\n\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80"
                              "\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\n\nb",
         "a thematic break");
    same(md("# T\n\npara"), "<b><font size=\"+3\">T</font></b>\n\npara", "a heading then a paragraph");

    // Inline.
    same(md("**bold** and *it*"), "<b>bold</b> and <i>it</i>", "strong and emphasis");
    same(md("__b__ _i_"), "<b>b</b> <i>i</i>", "underscore forms");
    same(md("snake_case_name"), "snake_case_name", "underscores inside a word stay");
    same(md("a * b"), "a * b", "a lone star is a star");
    same(md("`a<b`"), "a&lt;b", "a code span is literal and escaped");
    same(md("[Example](https://x.example/a?b=1&c=2)"),
         "<a href=\"https://x.example/a?b=1&amp;c=2\">Example</a>", "a link");
    same(md("<https://x.example>"), "<a href=\"https://x.example\">https://x.example</a>", "an autolink");
    same(md("![a cup](cup.png)"), "a cup", "an image is its alt text");
    same(md("\\*not\\*"), "*not*", "backslash escapes");
    same(md("x & y < z"), "x &amp; y &lt; z", "text is escaped for the markup");

    // The parser's side.
    {
        const Parsed p = parse(md("see [the guide](https://g.example/one) or [two](/two)"));
        same(p.plain, "see the guide or two", "links read as their text");
        check(p.links.size() == 2, "both addresses kept");
        if (p.links.size() == 2)
        {
            same(p.links[0], "https://g.example/one", "first address");
            same(p.links[1], "/two", "second address");
        }
        int linked = 0;
        for (const auto& r : p.runs)
            if (r.link >= 0)
            {
                ++linked;
                const std::string text = p.plain.substr(r.from, r.to - r.from);
                check(text == (r.link == 0 ? "the guide" : "two"), "run " + std::to_string(r.link) + " covers its text");
            }
        check(linked == 2, "a run per link");
    }
    {
        const Parsed p = parse("<a href=\"x?a=1&amp;b=2\">q</a>");
        check(p.links.size() == 1 && p.links[0] == "x?a=1&b=2", "an address's entities are undone");
    }
    {
        const Parsed p = parse(md("# Big"));
        check(p.runs.size() == 1 && p.runs[0].scale > 1.59f && p.runs[0].scale < 1.61f && p.runs[0].bold == 1,
              "a heading run is bold at 1.6x");
    }
    {
        const Parsed p = parse("<font size=\"-2\">small</font>");
        check(p.runs.size() == 1 && p.runs[0].scale > 0.59f && p.runs[0].scale < 0.61f, "size -2 is 0.6x");
    }
    {
        const Parsed p = parse("<font size=\"20\">abs</font>");
        check(p.runs.size() == 1 && p.runs[0].px == 20.0f && p.runs[0].scale == 0.0f, "an absolute size stays px");
    }
    {
        // Without somewhere to keep the addresses, a link is still one to draw.
        std::string                 plain;
        std::vector<dil::rich::Run> runs;
        const std::string           m = "<a href=\"u\">x</a>";
        dil::rich::parse(m.data(), m.data() + m.size(), plain, runs);
        check(runs.size() == 1 && runs[0].link == 0, "links without a vector still mark the run");
    }
    {
        // An attribute is found by its whole name, never inside another name or
        // a quoted value.
        Parsed p = parse("<a hreflang=\"en\" href=\"x\">q</a>");
        check(p.links.size() == 1 && p.links[0] == "x", "href, not the end of hreflang");
        p = parse("<a title=\"the href=y\" href=\"x\">q</a>");
        check(p.links.size() == 1 && p.links[0] == "x", "href, not one inside a quoted value");
        p = parse("<font color=\"#0000ff\" bgcolor=\"#ffff00\">c</font>");
        check(p.runs.size() == 1 && p.runs[0].has_color && p.runs[0].color == 0xFFFF0000u,   // 0xAABBGGRR
              "color, not the end of bgcolor");
        p = parse("<font style=\"font-size: 30px\" size=\"20\">s</font>");
        check(p.runs.size() == 1 && p.runs[0].px == 20.0f, "size, not the end of font-size in a value");
        p = parse("<font size=20 color=#ff0000>u</font>");
        check(p.runs.size() == 1 && p.runs[0].px == 20.0f && p.runs[0].has_color && p.runs[0].color == 0xFF0000FFu,
              "unquoted values");
        p = parse("<a HREF = 'x'>q</a>");
        check(p.links.size() == 1 && p.links[0] == "x", "any case, spaces round the =, single quotes");
    }
    {
        // Review 2026-11-02h: a character by number that is none -- NUL, a
        // surrogate, past U+10FFFF -- is U+FFFD, never a NUL or bytes that are
        // not UTF-8; one that is no number is left as written.
        same(parse("a&#0;b").plain, "a\xEF\xBF\xBD" "b", "&#0; is U+FFFD");
        same(parse("&#xD800;").plain, "\xEF\xBF\xBD", "a surrogate is U+FFFD");
        same(parse("&#x110000;&#99999999;").plain, "\xEF\xBF\xBD\xEF\xBF\xBD", "past Unicode is U+FFFD");
        same(parse("&#x41;&#66;").plain, "AB", "real ones still decode");
        same(parse("&#12ab;").plain, "&#12ab;", "no number: as written");

        // A closing tag closes its own tag (and what was left open inside it),
        // not whatever opened last; one that closes nothing open is ignored.
        Parsed p = parse("<b><i>x</b>y</i>z");
        check(p.plain == "xyz" && p.runs.size() == 1 && p.runs[0].to == 1 && p.runs[0].bold == 1 &&
                  p.runs[0].italic == 1,
              "</b> closes the <i> inside it: y and z are plain");
        p = parse("<i>a</b>b</i>c");
        bool all_italic = !p.runs.empty() && p.runs.back().to == 2;
        for (const dil::rich::Run& r : p.runs)
            all_italic = all_italic && r.italic == 1 && r.bold < 0;
        check(all_italic, "a stray </b> closes nothing: a and b italic, c plain");
        p = parse("<b/>plain<u>u</u>");
        check(p.runs.size() == 1 && p.runs[0].from == 5 && p.runs[0].underline == 1, "<b/> opens nothing");
        p = parse("<a href=http://x/>q</a>");
        check(p.links.size() == 1 && p.links[0] == "http://x/" && p.runs.size() == 1 && p.runs[0].link == 0,
              "an unquoted address ending in '/' is still a link");
    }

    // A paragraph of markers that never close: each `[` and `<` looked for its
    // closer through the rest of the paragraph -- quadratic, seconds on the
    // frame thread for a few hundred KB of such text. Linear now; each is
    // still the plain character it was.
    {
        const size_t n = 400000;
        const auto   t0 = std::chrono::steady_clock::now();
        const std::string a = md(std::string(n, '[') + "x(y)");
        const std::string b = md(std::string(n, '<') + "x");
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        std::printf("unclosed markers: %.0f ms\n", ms);
        check(a == std::string(n, '[') + "x(y)", "unclosed [ stay [");
        check(b.size() == n * 4 + 1 && b.compare(0, 8, "&lt;&lt;") == 0, "unclosed < stay &lt;");
        check(ms < 1000.0, "unclosed markers are linear (" + std::to_string((int)ms) + " ms)");
        // ...and what closes still closes, after markers that did not.
        same(md("[ [a](u) <b <https://x>"), "[ <a href=\"u\">a</a> &lt;b <a href=\"https://x\">https://x</a>",
             "a link and an autolink after unclosed markers");
    }

    // The markup parser's own: a '<' with no '>' after it searched the rest of
    // the text, once for each.
    {
        const auto        t0 = std::chrono::steady_clock::now();
        const Parsed      p  = parse(std::string(400000, '<') + "x");
        const double      ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        std::printf("unclosed '<' in markup: %.0f ms\n", ms);
        check(p.plain == std::string(400000, '<') + "x", "the '<'s stay text");
        check(ms < 1000.0, "unclosed '<' in markup is linear (" + std::to_string((int)ms) + " ms)");
    }

    // A closing tag whose kind is not open walked every open tag to find that
    // out: n `<b>` and then n `</i>` took n * n (review 2026-11-16; 20 s here
    // before, for text an app shows as it came).
    {
        const size_t n = 200000;
        std::string  m;
        for (size_t i = 0; i < n; ++i) m += "<b>";
        for (size_t i = 0; i < n; ++i) m += "</i>";
        m += "x";
        const auto   t0 = std::chrono::steady_clock::now();
        const Parsed p  = parse(m);
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        std::printf("closing tags of a kind not open: %.0f ms\n", ms);
        check(p.plain == "x" && p.runs.size() == 1 && p.runs[0].bold == 1, "the text after them is still bold");
        check(ms < 1000.0, "closing tags of a kind not open are linear (" + std::to_string((int)ms) + " ms)");
        // ...and the counts follow what a closing tag takes with it.
        const Parsed q = parse("<b>a<i>b<u>c</b>d</i>e</u>f<i>g</i>h");
        check(q.plain == "abcdefgh", "tags closed out of order: the text");
        check(q.runs.size() == 4 && q.runs[0].bold == 1 && q.runs[0].italic != 1 && q.runs[1].bold == 1 &&
              q.runs[1].italic == 1 && q.runs[2].underline == 1 && q.runs[2].to == 3 && q.runs[3].italic == 1 &&
              q.runs[3].bold != 1 && q.runs[3].from == 6 && q.runs[3].to == 7,
              "</b> closes the <i> and <u> inside it, their own closing tags then close nothing");
    }

    // Code spans (CommonMark 6.1): a run of backticks is closed by a run of
    // the same length, not by the first ticks of a longer one; a run nothing
    // closes is literal, all of it -- it was split, and its second tick
    // opened a span of one.
    same(md("``a```b``"), "a```b", "a longer run inside a span does not close it");
    same(md("`` `c`"), "`` c", "an unclosed run is literal, and a later span still works");
    same(md("a ```x"), "a ```x", "an unclosed run of three is three backticks");

    // Review 2026-11-21c.
    same(md("# C#"), "<b><font size=\"+3\">C#</font></b>", "B1: a '#' ending the title's word stays");
    same(md("## Done ##"), "<b><font size=\"+2\">Done</font></b>", "B1: a closing run after a blank goes");
    same(md("# #"), "<b><font size=\"+3\"></font></b>", "B1: a title of only a closing run is empty");
    same(md("[w](https://en.wikipedia.org/wiki/Foo_(bar))"),
         "<a href=\"https://en.wikipedia.org/wiki/Foo_(bar)\">w</a>", "B2: balanced parens in an address");
    same(md("[w](a\\)b)"), "<a href=\"a)b\">w</a>", "B2: an escaped ')' in an address");
    same(md("[t](u \"a title\")"), "<a href=\"u\">t</a>", "B2: a title is still dropped");
    same(md("[x](a(b c)"), "[x](a(b c)", "B2: a blank inside parens is no address");
    same(md("2 * 3 * 4"), "2 * 3 * 4", "B3: stars between blanks are stars");
    same(md("a ** b ** c"), "a ** b ** c", "B3: double stars between blanks too");
    same(md("*a *b*"), "<i>a *b</i>", "B3: a star after a blank does not close");
    same(md("**x** and *y*"), "<b>x</b> and <i>y</i>", "B3: flanked markers still work");
    same(md("````\n```\ninner\n```\n````"), "```\ninner\n```", "B4: a shorter fence does not close");
    same(md("```\na\n```python\nb\n```"), "a\n```python\nb", "B4: a fence with an info string does not close");
    same(md("~~~\na\n```\n~~~"), "a\n```", "B4: the other fence character does not close");
    same(md("one  \ntwo  "), "one<br>two", "S1: a hard break ending a paragraph is dropped");
    same(md("one\\\n\ntwo"), "one\n\ntwo", "S1: a backslash break before a blank line too");
    same(md("- item\ncontinued"), "  \xe2\x80\xa2 item continued", "S2: a lazy continuation joins its item");
    {
        // Links tried over and over in a paragraph with no ')' to close them,
        // and markers that never find a closer: still linear.
        std::string a, b;
        for (int k = 0; k < 50000; ++k)
            a += "[x](((y ";
        a += ")";
        for (int k = 0; k < 100000; ++k)
            b += "*a *";
        const auto   t0 = std::chrono::steady_clock::now();
        const std::string ma = md(a), mb = md(b);
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        std::printf("link and flanking tries: %.0f ms\n", ms);
        check(!ma.empty() && !mb.empty(), "link and flanking tries come out");
        check(ms < 1000.0, "link and flanking tries are linear (" + std::to_string((int)ms) + " ms)");
    }

    std::printf("%d of %d checks passed\n", g_checks - g_failed, g_checks);
    return g_failed ? 1 : 0;
}
