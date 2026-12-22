// dil::xml -- a small non-validating XML pull parser, for the documents an app
// reads rather than the ones it lays out: an EPUB's container.xml, its OPF
// package, its NCX and nav documents, a feed, a config file.
//
//     dil::xml::Reader xml(text.data(), text.size());
//     while (!xml.at_end())
//     {
//         if (xml.read_next() != dil::xml::Token::StartElement)
//             continue;
//         if (xml.name() == "rootfile")
//             path = std::string(xml.attribute("full-path"));
//         else if (xml.name() == "title")
//             title = xml.read_element_text();
//     }
//
// A stream reader: read_next() steps to the next token,
// name() and attributes() describe the element you are at, read_element_text()
// collects the text of one -- so code written against that ports across
// line by line.
//
// What it does:
//   * elements, attributes, text, CDATA, comments, processing instructions;
//     a <a/> is a StartElement and then an EndElement
//   * the five predefined entities, numeric character references, and general
//     entities a DOCTYPE's internal subset declares; an entity it does not know
//     is kept as written rather than made an error. An entity whose text holds
//     markup (<!ENTITY sig "<b>Jo</b>">) is read as markup where it is used in
//     an element's content -- its elements are elements, and
//     they have to close inside it; in an attribute value its text is text.
//   * namespaces: name() is the local name, prefix() the prefix, namespace_uri()
//     what the prefix stands for where it is written; xmlns declarations are not
//     attributes
//   * UTF-8 (with or without a BOM), UTF-16 with a BOM, and a declared
//     ISO-8859-1 or windows-1252, all delivered as UTF-8. Another declared
//     encoding is read as UTF-8; bytes are passed through unchecked.
//   * line ends normalised to \n in text, whitespace in attribute values to a
//     space, as the standard says.
//
// What it does not: validate anything (a DTD is skipped, not obeyed), fetch
// external entities, or resolve entities of its own devising beyond internal
// general ones.
//
// Malformed input stops the parse this way: the token becomes
// Invalid, at_end() is true, and error() says what and where. Everything read
// before that stays valid, which is what lets a reader use a book whose last
// tag is broken.
//
// The views it hands out (names, attribute values, text) point into the input
// or into the reader, and last until the next read_next(); the input itself is
// borrowed and has to outlive the Reader. Nothing throws (the runtime is built
// -fno-exceptions). Its own translation unit, linked only by an app that names
// dil::xml.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include <deque>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace dil {
namespace xml {

enum class Token : uint8_t
{
    None,                    // nothing read yet
    Invalid,                 // an error; see error()
    StartDocument,           // the first token, always
    EndDocument,
    StartElement,
    EndElement,
    Characters,              // text, or a CDATA section (is_cdata())
    Comment,
    Dtd,                     // <!DOCTYPE ...>; text() is what follows the keyword, up to the final '>'
    ProcessingInstruction,   // target in processing_target(), the rest in text()
};

struct Attribute
{
    std::string_view qualified_name;    // "epub:type"
    std::string_view prefix;            // "epub"
    std::string_view name;              // "type"
    std::string_view namespace_uri;     // empty for an unprefixed attribute
    std::string_view value;             // entities resolved
};

struct Error
{
    std::string message;
    uint64_t    line   = 0;             // 1-based
    uint64_t    column = 0;             // 1-based, in bytes
    uint64_t    offset = 0;             // into the text as delivered (UTF-8)
};

// What read_element_text() does about a child element.
enum class ElementText : uint8_t
{
    ErrorOnUnexpectedElement,   // stop, with an error: what the text is expected to hold is text
    SkipChildElements,          // leave the children out, keep the text around them
    IncludeChildElements,       // keep the text of the children too
};

class Reader
{
public:
    Reader() = default;
    Reader(const char* data, size_t size) { set_data(data, size); }
    explicit Reader(std::string_view text) { set_data(text.data(), text.size()); }
    Reader(const Reader&) = delete;
    Reader& operator=(const Reader&) = delete;

    // Starts over on `data`, which is borrowed unless it needs converting to
    // UTF-8 (then a copy is made).
    void set_data(const char* data, size_t size);

    // Reads the next token and returns it. After the end or an error it keeps
    // returning that.
    Token read_next();

    Token token() const { return token_; }
    bool  at_end() const { return token_ == Token::EndDocument || token_ == Token::Invalid; }
    bool  has_error() const { return token_ == Token::Invalid; }
    const Error& error() const { return error_; }

    // The current element (at a StartElement or EndElement).
    std::string_view name() const { return local_; }
    std::string_view qualified_name() const { return qname_; }
    std::string_view prefix() const { return prefix_; }
    std::string_view namespace_uri() const { return uri_; }

    // The attributes of the element (at a StartElement), in document order.
    const std::vector<Attribute>& attributes() const { return attrs_; }
    // One by qualified name ("href", "epub:type"); empty if it is not there.
    std::string_view attribute(std::string_view qualified_name) const;
    bool has_attribute(std::string_view qualified_name) const;
    // One by namespace and local name.
    std::string_view attribute(std::string_view namespace_uri, std::string_view name) const;

    // Characters, Comment, Dtd or ProcessingInstruction: the data. Entities are
    // resolved in characters; a comment, a DTD and an instruction are as written.
    std::string_view text() const { return text_view_; }
    bool is_whitespace() const;
    bool is_cdata() const { return cdata_; }
    std::string_view processing_target() const { return pi_target_; }

    // From a StartElement: the text of the element, and the reader ends up at
    // its EndElement. See ElementText for a child element.
    std::string read_element_text(ElementText mode = ElementText::ErrorOnUnexpectedElement);
    // Reads on to the end of the current element, leaving out whatever is inside
    // it: from a StartElement (or from inside the element) the reader ends up at
    // its EndElement. For skipping elements the caller does not know.
    void skip_current_element();

    // What the document declared, if it had an XML declaration.
    std::string_view xml_version() const { return version_; }
    std::string_view document_encoding() const { return encoding_; }

    // The namespace a prefix stands for at the current element ("" for the
    // default namespace); empty if it is not declared. At an EndElement this is
    // still the namespaces of that element.
    std::string_view lookup_namespace(std::string_view prefix) const;

    // How deep the elements may nest before it is an error (default 1024). The
    // parser keeps its own stack, so this is about memory, not about the call
    // stack.
    void set_max_depth(size_t depth) { max_depth_ = depth; }

    // Where the current token started. The line and column are counted from the
    // start of the text each time they are asked for, so ask when you need them
    // (an error already carries them), not on every token.
    uint64_t line_number() const;
    uint64_t column_number() const;
    uint64_t offset() const { return token_start_; }

private:
    struct Open
    {
        std::string_view qname;
        size_t           ns_base = 0;
    };
    struct Ns
    {
        std::string prefix;
        std::string uri;
    };
    struct Entity
    {
        std::string name;
        std::string value;
        int8_t      markup = -1;         // whether its text holds markup: -1 not worked out yet
    };
    // An entity whose text is markup, being read in place of its reference:
    // where the text it stands in carries on, and how deep the elements were.
    struct Frame
    {
        const char* data;
        size_t      size;
        size_t      resume;
        size_t      depth;
    };

    Token fail(std::string message);
    Token read_text();
    Token read_bang();                   // <!-- --> <![CDATA[ ]]> <!DOCTYPE
    Token read_pi();
    Token read_start_tag();
    Token read_end_tag();
    Token emit_end();                    // the EndElement of the innermost open element
    bool  read_declaration();
    void  read_dtd_entities(std::string_view dtd);
    void  finish_element_names(std::string_view qname);
    bool  decode(std::string_view raw, bool attribute, std::string& out, int depth = 0);
    Entity* find_entity(std::string_view name);
    bool  has_markup(Entity& e, int depth);
    Token enter_entity(Entity& e, size_t resume);
    std::string_view lookup(std::string_view prefix, bool for_attribute) const;
    void  position_of(uint64_t offset, uint64_t& line, uint64_t& column) const;

    const char*  data_ = nullptr;
    size_t       size_ = 0;
    // Where position_of() last counted to: a reader asked for the line of
    // every token went over the document from its start each time, which is
    // quadratic in its size. Tokens only move forward, so the count carries
    // on from here (and starts over for an offset before it).
    mutable uint64_t at_offset_ = 0, at_line_ = 1, at_line_start_ = 0;
    size_t       pos_  = 0;
    std::string  owned_;                 // the input converted to UTF-8, if it had to be
    // The document itself: data_ is an entity's text while one is read as
    // markup (frames_), and positions are always the document's -- the
    // reference's (frame_ref_) for whatever an entity's text holds.
    const char*        doc_data_ = nullptr;
    size_t             doc_size_ = 0;
    std::vector<Frame> frames_;
    size_t             frame_ref_ = 0;
    size_t             frame_bytes_ = 0;  // entity text read as markup, all told

    Token        token_ = Token::None;
    size_t       token_start_ = 0;
    bool         started_ = false;
    bool         seen_root_ = false;
    bool         pending_end_ = false;   // the EndElement of a <a/>
    size_t       max_depth_ = 1024;
    Error        error_;

    std::vector<Open>   stack_;
    std::vector<Ns>     ns_;
    std::vector<Entity> entities_;
    // Each entity's index by name: a reference was a scan of up to 4096 of
    // them (review 2026-11-21b A4). Keys are copies, so a copied Reader is fine.
    std::unordered_map<std::string, size_t> entity_at_;

    std::string_view qname_, prefix_, local_;
    std::string      uri_;
    std::vector<Attribute>   attrs_;
    std::deque<std::string> attr_store_;    // decoded values that could not point into the input
    size_t           attr_used_ = 0;        // how many of them this element uses
    std::string_view text_view_;
    std::string      text_;
    std::string_view pi_target_;
    bool             ended_ = false;        // at an EndElement whose namespaces are not popped yet
    size_t           ended_ns_base_ = 0;
    const char*      decode_error_ = nullptr;
    bool             cdata_ = false;
    size_t           expanded_ = 0;         // bytes entities have grown this token by
    std::string_view version_, encoding_;
};

} // namespace xml
} // namespace dil
