// DIL - CSS syntax (https://www.w3.org/TR/css-syntax-3/): tokens, component
// values, rules and declarations. Internal to dil_style*.cpp. Nothing here knows
// what a selector or a property means.
#pragma once

#include <stdint.h>

#include <string>
#include <string_view>
#include <vector>

namespace dil {
namespace doc {
namespace css {

enum class T : uint8_t
{
    Ident,
    Function,     // text: the name; children: the arguments
    AtKeyword,
    Hash,         // id_hash: the text would be an identifier
    String,
    BadString,
    Url,
    BadUrl,
    Delim,        // text: the one character
    Number,
    Percentage,
    Dimension,    // text: the unit, as written
    Space,
    Cdo,
    Cdc,
    Colon,
    Semicolon,
    Comma,
    Square,       // [] block
    Paren,        // () block
    Curly,        // {} block
    CloseSquare,
    CloseParen,
    CloseCurly,
};

// A component value: a token, or a block or function with what is inside it.
struct Value
{
    T           type = T::Delim;
    bool        id_hash = false;
    bool        integer = false;    // a numeric token written without '.' or exponent
    float       number = 0.0f;
    std::string text;
    std::string repr;               // a numeric token as written
    std::vector<Value> children;

    bool delim(char c) const { return type == T::Delim && text.size() == 1 && text[0] == c; }
};

using Values = std::vector<Value>;

struct Rule
{
    bool        at = false;
    std::string name;       // of an at-rule, lower-cased
    Values      prelude;
    bool        has_block = false;
    Values      block;
};

struct Declaration
{
    std::string name;       // lower-cased; a custom property keeps its case
    Values      value;      // without the outer white space and "!important"
    bool        important = false;
};

// Everything as component values, comments gone.
Values parse_values(std::string_view input);

// The rules of a stylesheet, or of the block of a grouping rule.
std::vector<Rule> parse_rules(const Values& values, bool top_level);

// The declarations of a style block or a style="" attribute.
std::vector<Declaration> parse_declarations(const Values& values);

// ASCII only, which is all CSS's keywords need.
std::string lower(std::string_view s);
bool        iequals(std::string_view a, std::string_view b);

} // namespace css
} // namespace doc
} // namespace dil
