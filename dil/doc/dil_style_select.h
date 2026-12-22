// DIL - CSS selectors (https://www.w3.org/TR/selectors-4/) over dil::doc::html's
// tree. Internal to dil_style*.cpp.
//
// Matched: type, universal, id, class, every attribute operator, the structural
// pseudo-classes, :not() / :is() / :where(), :root, :empty, :link, and the four
// combinators. Valid but never matching, as nothing here is interactive or
// generates content: :hover and its kind, and the pseudo-elements.
#pragma once

#include "dil/doc/dil_html.h"
#include "dil/doc/dil_style_syntax.h"

namespace dil {
namespace doc {
namespace css {

struct Selector;

struct Simple
{
    enum class K : uint8_t
    {
        Type, Universal, Id, Class,
        Attr,           // op: 0 presence, '=', '~', '|', '^', '$', '*'
        Nth,            // a*n+b; from_end, of_type
        Only,           // of_type
        Root, Empty, Link,
        Not, Is, Where, // list
        Never,
    };
    K           kind = K::Never;
    char        op = 0;
    bool        ignore_case = false;    // [a="v" i]
    bool        from_end = false;
    bool        of_type = false;
    int         a = 0, b = 0;
    std::string name;       // as written
    std::string lname;      // lower-cased
    std::string value;
    std::vector<Selector> list;
};

struct Compound
{
    std::vector<Simple> simples;
};

struct Selector
{
    std::vector<Compound> compounds;
    std::vector<char>     combinators;  // between i and i+1: ' ', '>', '+', '~'
    uint32_t              specificity = 0;  // ids << 16 | classes << 8 | types
};

// A selector list. false (and nothing in `out`) if any selector of it is not
// understood: the whole rule is then dropped.
bool parse_selector_list(const Values& prelude, std::vector<Selector>& out);

// The structural questions, answered once per node however many rules ask.
class Matcher
{
public:
    explicit Matcher(const html::Dom& dom) : dom_(dom) {}

    bool matches(const Selector& s, int node);

private:
    enum class R : uint8_t { Yes, No, NoSiblings, Never };

    R    match_from(const Selector& s, size_t i, int node);
    bool compound(const Compound& c, int node);
    bool simple(const Simple& s, int node);
    int  parent_element(int node) const;
    int  prev_element(int node) const;
    int  next_element(int node) const;
    // 1-based place among the element siblings, from the front or the back,
    // counting all of them or those of its type.
    int  index_of(int node, bool from_end, bool of_type);

    const html::Dom& dom_;
    std::vector<int> index_[4];     // by from_end + 2 * of_type; 0: not known yet
};

} // namespace css
} // namespace doc
} // namespace dil
