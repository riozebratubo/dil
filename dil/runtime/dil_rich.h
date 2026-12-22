// DIL - the rich-text subset, as a parser both sides can use.
//
// `<b>`, `<i>`, `<u>`, `<s>`, `<font color size>`, `<a>`, `<br>` and the usual entities, turned into
// a plain string and the runs of look over it. Deliberately free of everything
// else in DIL -- no dil.h, no Color -- because dilc compiles markup written as
// a literal with the same code the runtime parses a built one with, and dilc is
// a host tool that cannot include the device runtime.
//
// Implemented in dil_rich_parse.cpp.
#pragma once

#include <stdint.h>

#include <string>
#include <vector>

namespace dil {
namespace rich {

// One run of the plain string with a look of its own. -1 is "as the element has
// it", which is what nesting leaves alone; `px` 0 and `has_color` false mean
// the same for those two.
struct Run
{
    uint32_t from = 0, to = 0;
    int8_t   bold   = -1;
    int8_t   italic = -1;
    float    px     = 0.0f;
    uint32_t color  = 0;        // packed 0xAABBGGRR, as everything else is
    bool     has_color = false;
    // `<font size="+2">`: a size relative to the element's, as a factor (1.4);
    // 0 is none. What a Markdown heading is drawn at.
    float    scale  = 0.0f;
    // Inside `<a href="...">`: the index of its address in the links parse()
    // gave back, drawn in the element's linkColor unless a colour is set.
    int16_t  link   = -1;
    // `<u>`; `<s>` or `<del>`. A link is underlined as well.
    int8_t   underline = -1;
    int8_t   strike    = -1;
};

// Markup in, plain text and its runs out. Anything the subset does not know --
// another tag, an entity that is not one of the usual ones -- is dropped rather
// than shown, which is what a subset has to do with the rest. `links`, when
// given, receives the address of every `<a href>`, in order; a run's `link`
// indexes it.
void parse(const char* begin, const char* end, std::string& out, std::vector<Run>& runs,
           std::vector<std::string>* links = nullptr);

// Markdown in, the subset above out: Text.MarkdownText. Headings, paragraphs,
// lists, quotes, fenced code, rules, emphasis, code spans, links and images'
// alt text -- see dil_rich_md.cpp for what it reads.
std::string markdown_to_markup(const char* begin, const char* end);

// Whether the string has anything in it that would be parsed as markup, which
// is what Text.AutoText asks.
bool looks_like_markup(const char* begin, const char* end);

} // namespace rich
} // namespace dil
