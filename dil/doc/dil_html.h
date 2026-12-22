// DIL - HTML parsing: the tokenizer and tree construction of the HTML standard
// (https://html.spec.whatwg.org/, section 13.2), for documents that are read and
// never scripted.
//
// Input is UTF-8 bytes. All of HTML's syntax is ASCII, so other text is carried
// through as bytes; malformed sequences become U+FFFD first.
//
// One departure from the standard, for the XHTML that e-books are made of: in a
// document that says it is XHTML (an XML declaration, or <html xmlns=...> naming
// the XHTML namespace) a self-closing tag closes its element. Without this an
// <a id="p1"/> or a <title/> would swallow what follows it.
#pragma once

#include <stdint.h>

#include <string>
#include <string_view>
#include <vector>

namespace dil {
namespace doc {
namespace html {

enum class Kind : uint8_t { Document, Doctype, Element, Text, Comment, Fragment };
enum class Ns : uint8_t { Html, Svg, MathMl };

struct Attr
{
    // As written, lower-cased, with foreign content's case adjustments
    // ("viewBox"); a namespaced one keeps its colon ("xlink:href").
    std::string name;
    std::string value;
};

struct Node
{
    Kind        kind = Kind::Element;
    Ns          ns   = Ns::Html;
    int         parent      = -1;
    int         first_child = -1;
    int         last_child  = -1;
    int         prev        = -1;
    int         next        = -1;
    std::string name;            // element or doctype name
    std::string data;            // text or comment
    std::vector<Attr> attrs;

    // The attribute's value, or null.
    const std::string* attr(std::string_view n) const
    {
        for (const Attr& a : attrs)
            if (a.name == n)
                return &a.value;
        return nullptr;
    }
};

// Nodes are addressed by index; node 0 is the document. A <template>'s contents
// are under a Fragment node that is its only child.
struct Dom
{
    std::vector<Node> nodes;
    bool quirks = false;
    bool xhtml  = false;

    const Node& operator[](int i) const { return nodes[(size_t)i]; }
};

Dom parse(const char* begin, const char* end);

// The same, for a fragment in the context of an element (the standard's
// fragment case). The parsed nodes are the children of the root <html> element.
Dom parse_fragment(const char* begin, const char* end, Ns context_ns, std::string_view context_name);

// UTF-8 with CR and CRLF made LF, a leading byte order mark dropped, and
// malformed sequences replaced by U+FFFD.
std::string preprocess(const char* begin, const char* end);

void append_utf8(std::string& out, uint32_t codepoint);

} // namespace html
} // namespace doc
} // namespace dil
