// DIL - the HTML tokenizer (HTML standard 13.2.5). Internal to dil_html_*.cpp.
#pragma once

#include "dil/doc/dil_html.h"

namespace dil {
namespace doc {
namespace html {

enum class Tok : uint8_t
{
    Doctype,
    StartTag,
    EndTag,
    Comment,
    Space,      // a run of tab, LF, FF and space
    Text,       // a run of anything else
    Null,       // one U+0000 in data
    Eof,
};

struct Token
{
    Tok         type = Tok::Eof;
    bool        self_closing = false;
    bool        force_quirks = false;
    bool        has_public = false;
    bool        has_system = false;
    std::string name;       // tag or doctype name
    std::string data;       // text or comment
    std::string public_id;
    std::string system_id;
    std::vector<Attr> attrs;
};

// The states the tree builder switches the tokenizer into.
enum class Content : uint8_t { Data, Rcdata, Rawtext, ScriptData, Plaintext };

class Tokenizer
{
public:
    // `input` is preprocess()ed and outlives the tokenizer.
    explicit Tokenizer(std::string_view input) : in_(input) {}

    void next(Token& out);

    // Applies from the next token; `end_tag` is the element whose end tag
    // leaves the state again.
    void set_content(Content c, std::string_view end_tag)
    {
        content_ = c;
        last_start_ = end_tag;
    }

    // Whether "<![CDATA[" opens a section: only in foreign content.
    void set_cdata_allowed(bool allowed) { cdata_ = allowed; }

private:
    int  peek(size_t ahead = 0) const
    {
        return pos_ + ahead < in_.size() ? (unsigned char)in_[pos_ + ahead] : -1;
    }
    bool at_end_tag() const;      // "</name" followed by space, '/' or '>'
    bool data_token(Token& out);
    void raw_token(Token& out);
    void script_token(Token& out);
    bool markup(Token& out);
    void tag(Token& out, bool end);
    void comment(Token& out);
    void bogus_comment(Token& out);
    void doctype(Token& out);
    void char_ref(std::string& out, bool in_attribute);

    std::string_view in_;
    size_t      pos_ = 0;
    Content     content_ = Content::Data;
    bool        cdata_ = false;
    bool        in_cdata_ = false;
    int         script_state_ = 0;      // 0 plain, 1 escaped, 2 double escaped
    std::string last_start_;
};

} // namespace html
} // namespace doc
} // namespace dil
