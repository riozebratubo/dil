// DIL - CSS selectors. See dil_style_select.h.
#include "dil/doc/dil_style_select.h"

#include <algorithm>
#include <map>

namespace dil {
namespace doc {
namespace css {

namespace {

constexpr int kMaxNesting = 8;          // :not(:is(:not(...)))
constexpr size_t kMaxCompounds = 256;   // bounds match_from()'s recursion

bool is_html_space(char c)
{
    return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f';
}

uint32_t add_specificity(uint32_t a, uint32_t b)
{
    uint32_t out = 0;
    for (int shift = 0; shift <= 16; shift += 8)
    {
        const uint32_t sum = ((a >> shift) & 0xFF) + ((b >> shift) & 0xFF);
        out |= std::min<uint32_t>(sum, 255u) << shift;   // (uint32_t is not `unsigned` on every target)
    }
    return out;
}

// --- parsing ----------------------------------------------------------------

// "odd", "even", "7", "-n+3", "2n - 1" (the An+B microsyntax).
bool parse_nth(const Values& args, int& a, int& b)
{
    std::string s;
    for (const Value& v : args)
    {
        switch (v.type)
        {
        case T::Space:     s += ' '; break;
        case T::Ident:     s += v.text; break;
        case T::Number:    s += v.repr; break;
        case T::Dimension: s += v.repr + v.text; break;
        case T::Delim:     s += v.text; break;
        default:           return false;
        }
    }
    s = lower(s);
    while (!s.empty() && s.back() == ' ')
        s.pop_back();
    size_t i = 0;
    while (i < s.size() && s[i] == ' ')
        ++i;
    const std::string rest = s.substr(i);
    if (rest == "odd" || rest == "even")
    {
        a = 2;
        b = rest == "odd" ? 1 : 0;
        return true;
    }
    auto digits = [&](int& out) {
        const size_t start = i;
        long v = 0;
        while (i < s.size() && s[i] >= '0' && s[i] <= '9')
        {
            v = std::min(v * 10 + (s[i] - '0'), 1000000L);
            ++i;
        }
        out = (int)v;
        return i > start;
    };
    auto spaces = [&] {
        while (i < s.size() && s[i] == ' ')
            ++i;
    };

    int sign = 1;
    if (i < s.size() && (s[i] == '+' || s[i] == '-'))
        sign = s[i++] == '-' ? -1 : 1;
    int number = 0;
    const bool has_number = digits(number);
    if (i >= s.size())
    {
        a = 0;
        b = sign * number;
        return has_number;
    }
    if (s[i] != 'n')
        return false;
    ++i;
    a = sign * (has_number ? number : 1);
    b = 0;
    spaces();
    if (i >= s.size())
        return true;
    if (s[i] != '+' && s[i] != '-')
        return false;
    sign = s[i++] == '-' ? -1 : 1;
    spaces();
    if (!digits(number) || i != s.size())
        return false;
    b = sign * number;
    return true;
}

bool parse_list(const Values& v, size_t begin, size_t end, int depth, std::vector<Selector>& out);

bool parse_attr(const Values& in, Simple& s)
{
    size_t i = 0;
    const size_t n = in.size();
    auto spaces = [&] {
        while (i < n && in[i].type == T::Space)
            ++i;
    };
    spaces();
    // name, prefix|name, *|name or |name. A prefix is kept as written, which is
    // how HTML's parser keeps "epub:type".
    std::string prefix;
    if (i + 1 < n && in[i].delim('*') && in[i + 1].delim('|'))
        i += 2;
    else if (i < n && in[i].delim('|'))
        ++i;
    else if (i + 2 < n && in[i].type == T::Ident && in[i + 1].delim('|') && in[i + 2].type == T::Ident)
    {
        prefix = in[i].text + ":";
        i += 2;
    }
    if (i >= n || in[i].type != T::Ident)
        return false;
    s.kind = Simple::K::Attr;
    s.name = prefix + in[i++].text;
    s.lname = lower(s.name);
    spaces();
    if (i >= n)
        return true;
    if (in[i].type != T::Delim)
        return false;
    const char op = in[i].text[0];
    if (op == '=')
        ++i;
    else if ((op == '~' || op == '|' || op == '^' || op == '$' || op == '*') && i + 1 < n && in[i + 1].delim('='))
        i += 2;
    else
        return false;
    s.op = op;
    spaces();
    if (i >= n || (in[i].type != T::Ident && in[i].type != T::String))
        return false;
    s.value = in[i++].text;
    spaces();
    if (i < n && in[i].type == T::Ident && (iequals(in[i].text, "i") || iequals(in[i].text, "s")))
    {
        s.ignore_case = iequals(in[i].text, "i");
        ++i;
        spaces();
    }
    return i == n;
}

// A pseudo-class or pseudo-element, v[i] being what follows the first ':'.
bool parse_pseudo(const Values& v, size_t& i, size_t end, int depth, Simple& s, uint32_t& specificity)
{
    const uint32_t a_class = 1u << 8;
    if (i < end && v[i].type == T::Colon)
    {
        // A pseudo-element: fine, and matches no element.
        ++i;
        if (i >= end || (v[i].type != T::Ident && v[i].type != T::Function))
            return false;
        ++i;
        s.kind = Simple::K::Never;
        specificity = 1;
        return true;
    }
    if (i >= end)
        return false;
    const Value& t = v[i++];
    const std::string name = lower(t.text);
    specificity = a_class;

    if (t.type == T::Ident)
    {
        if (name == "first-child" || name == "last-child" || name == "first-of-type" || name == "last-of-type")
        {
            s.kind = Simple::K::Nth;
            s.a = 0;
            s.b = 1;
            s.from_end = name[0] == 'l';
            s.of_type = name.find("of-type") != std::string::npos;
            return true;
        }
        if (name == "only-child" || name == "only-of-type")
        {
            s.kind = Simple::K::Only;
            s.of_type = name == "only-of-type";
            return true;
        }
        if (name == "root")
        {
            s.kind = Simple::K::Root;
            return true;
        }
        if (name == "empty")
        {
            s.kind = Simple::K::Empty;
            return true;
        }
        if (name == "link" || name == "any-link")
        {
            s.kind = Simple::K::Link;
            return true;
        }
        if (name == "before" || name == "after" || name == "first-line" || name == "first-letter")
        {
            s.kind = Simple::K::Never;
            specificity = 1;
            return true;
        }
        static const char* const inert[] = { "hover", "active", "focus", "focus-visible", "focus-within",
                                             "visited", "target", "checked", "disabled", "enabled" };
        for (const char* k : inert)
            if (name == k)
            {
                s.kind = Simple::K::Never;
                return true;
            }
        return false;
    }
    if (t.type != T::Function)
        return false;

    if (name == "nth-child" || name == "nth-last-child" || name == "nth-of-type" || name == "nth-last-of-type")
    {
        s.kind = Simple::K::Nth;
        s.from_end = name.find("-last-") != std::string::npos;
        s.of_type = name.find("of-type") != std::string::npos;
        return parse_nth(t.children, s.a, s.b);
    }
    if (name == "not" || name == "is" || name == "where")
    {
        if (depth >= kMaxNesting || !parse_list(t.children, 0, t.children.size(), depth + 1, s.list))
            return false;
        s.kind = name == "not" ? Simple::K::Not : name == "is" ? Simple::K::Is : Simple::K::Where;
        specificity = 0;
        if (s.kind != Simple::K::Where)
            for (const Selector& inner : s.list)
                specificity = std::max(specificity, inner.specificity);
        return true;
    }
    return false;
}

// One complex selector in v[begin, end), with no surrounding white space.
bool parse_one(const Values& v, size_t begin, size_t end, int depth, Selector& out)
{
    size_t i = begin;
    for (;;)
    {
        Compound compound;
        bool first = true;
        while (i < end)
        {
            const Value& t = v[i];
            Simple s;
            uint32_t specificity = 0;
            // A type or '*', alone or after a namespace prefix (which is
            // not held against the element).
            const bool prefix = first && i + 2 < end && (t.type == T::Ident || t.delim('*')) && v[i + 1].delim('|')
                && (v[i + 2].type == T::Ident || v[i + 2].delim('*'));
            if (prefix)
            {
                i += 2;
                continue;
            }
            if (first && t.type == T::Ident)
            {
                s.kind = Simple::K::Type;
                s.name = t.text;
                s.lname = lower(t.text);
                specificity = 1;
                ++i;
            }
            else if (first && t.delim('*'))
            {
                s.kind = Simple::K::Universal;
                ++i;
            }
            else if (t.type == T::Hash && t.id_hash)
            {
                s.kind = Simple::K::Id;
                s.name = t.text;
                specificity = 1u << 16;
                ++i;
            }
            else if (t.delim('.') && i + 1 < end && v[i + 1].type == T::Ident)
            {
                s.kind = Simple::K::Class;
                s.name = v[i + 1].text;
                specificity = 1u << 8;
                i += 2;
            }
            else if (t.type == T::Square)
            {
                if (!parse_attr(t.children, s))
                    return false;
                specificity = 1u << 8;
                ++i;
            }
            else if (t.type == T::Colon)
            {
                ++i;
                if (!parse_pseudo(v, i, end, depth, s, specificity))
                    return false;
            }
            else
                break;
            first = false;
            out.specificity = add_specificity(out.specificity, specificity);
            compound.simples.push_back(std::move(s));
        }
        if (compound.simples.empty())
            return false;
        out.compounds.push_back(std::move(compound));
        if (i >= end)
            return true;
        if (out.compounds.size() >= kMaxCompounds)
            return false;

        bool spaced = false;
        while (i < end && v[i].type == T::Space)
        {
            spaced = true;
            ++i;
        }
        char combinator = ' ';
        if (i < end && (v[i].delim('>') || v[i].delim('+') || v[i].delim('~')))
        {
            combinator = v[i++].text[0];
            while (i < end && v[i].type == T::Space)
                ++i;
        }
        else if (!spaced)
            return false;
        out.combinators.push_back(combinator);
    }
}

bool parse_list(const Values& v, size_t begin, size_t end, int depth, std::vector<Selector>& out)
{
    size_t start = begin;
    for (size_t i = begin; i <= end; ++i)
    {
        if (i < end && v[i].type != T::Comma)
            continue;
        size_t a = start, b = i;
        while (a < b && v[a].type == T::Space)
            ++a;
        while (b > a && v[b - 1].type == T::Space)
            --b;
        Selector s;
        if (a == b || !parse_one(v, a, b, depth, s))
        {
            out.clear();
            return false;
        }
        out.push_back(std::move(s));
        start = i + 1;
    }
    return true;
}

// --- matching ---------------------------------------------------------------

bool equal(std::string_view a, std::string_view b, bool ignore_case)
{
    return ignore_case ? iequals(a, b) : a == b;
}

// Whether `word` is one of the white-space separated words of `list`.
bool has_word(std::string_view list, std::string_view word, bool ignore_case)
{
    size_t i = 0;
    while (i < list.size())
    {
        while (i < list.size() && is_html_space(list[i]))
            ++i;
        const size_t start = i;
        while (i < list.size() && !is_html_space(list[i]))
            ++i;
        if (i > start && equal(list.substr(start, i - start), word, ignore_case))
            return true;
    }
    return false;
}

bool attr_matches(const Simple& s, std::string_view have)
{
    const std::string_view want = s.value;
    const bool ic = s.ignore_case;
    switch (s.op)
    {
    case 0:   return true;
    case '=': return equal(have, want, ic);
    case '~': return has_word(have, want, ic);
    case '|':
        return equal(have, want, ic)
            || (have.size() > want.size() && have[want.size()] == '-' && equal(have.substr(0, want.size()), want, ic));
    case '^': return !want.empty() && have.size() >= want.size() && equal(have.substr(0, want.size()), want, ic);
    case '$':
        return !want.empty() && have.size() >= want.size() && equal(have.substr(have.size() - want.size()), want, ic);
    case '*':
        if (want.empty() || have.size() < want.size())
            return false;
        for (size_t i = 0; i + want.size() <= have.size(); ++i)
            if (equal(have.substr(i, want.size()), want, ic))
                return true;
        return false;
    default:  return false;
    }
}

} // namespace

bool parse_selector_list(const Values& prelude, std::vector<Selector>& out)
{
    out.clear();
    return parse_list(prelude, 0, prelude.size(), 0, out);
}

int Matcher::parent_element(int node) const
{
    const int p = dom_[node].parent;
    return p >= 0 && dom_[p].kind == html::Kind::Element ? p : -1;
}

int Matcher::prev_element(int node) const
{
    for (int i = dom_[node].prev; i >= 0; i = dom_[i].prev)
        if (dom_[i].kind == html::Kind::Element)
            return i;
    return -1;
}

int Matcher::next_element(int node) const
{
    for (int i = dom_[node].next; i >= 0; i = dom_[i].next)
        if (dom_[i].kind == html::Kind::Element)
            return i;
    return -1;
}

int Matcher::index_of(int node, bool from_end, bool of_type)
{
    std::vector<int>& index = index_[(from_end ? 1 : 0) + (of_type ? 2 : 0)];
    if (index.empty())
        index.assign(dom_.nodes.size(), 0);
    if (index[(size_t)node] == 0)
    {
        // All of the parent's children at once.
        const int parent = dom_[node].parent;
        std::map<std::string_view, int> per_type;
        int all = 0;
        const int first = parent < 0 ? node : from_end ? dom_[parent].last_child : dom_[parent].first_child;
        for (int i = first; i >= 0; i = from_end ? dom_[i].prev : dom_[i].next)
            if (dom_[i].kind == html::Kind::Element)
                index[(size_t)i] = of_type ? ++per_type[dom_[i].name] : ++all;
    }
    return index[(size_t)node];
}

bool Matcher::simple(const Simple& s, int node)
{
    const html::Node& e = dom_[node];
    switch (s.kind)
    {
    case Simple::K::Universal:
        return true;
    case Simple::K::Type:
        return e.ns == html::Ns::Html ? e.name == s.lname : e.name == s.name;
    case Simple::K::Id:
    {
        const std::string* id = e.attr("id");
        return id && *id == s.name;
    }
    case Simple::K::Class:
    {
        const std::string* cls = e.attr("class");
        return cls && has_word(*cls, s.name, false);
    }
    case Simple::K::Attr:
        for (const html::Attr& a : e.attrs)
            if (iequals(a.name, s.lname))
                return attr_matches(s, a.value);
        return false;
    case Simple::K::Nth:
    {
        const int at = index_of(node, s.from_end, s.of_type);
        const int rest = at - s.b;
        if (s.a == 0)
            return rest == 0;
        return rest % s.a == 0 && rest / s.a >= 0;
    }
    case Simple::K::Only:
        return index_of(node, false, s.of_type) == 1 && index_of(node, true, s.of_type) == 1;
    case Simple::K::Root:
        return e.parent >= 0 && dom_[e.parent].kind == html::Kind::Document;
    case Simple::K::Empty:
        for (int i = e.first_child; i >= 0; i = dom_[i].next)
            if (dom_[i].kind != html::Kind::Comment)
                return false;
        return true;
    case Simple::K::Link:
        return e.ns == html::Ns::Html && (e.name == "a" || e.name == "area") && e.attr("href");
    case Simple::K::Not:
    case Simple::K::Is:
    case Simple::K::Where:
    {
        bool any = false;
        for (const Selector& inner : s.list)
            if (matches(inner, node))
            {
                any = true;
                break;
            }
        return s.kind == Simple::K::Not ? !any : any;
    }
    case Simple::K::Never:
        return false;
    }
    return false;
}

bool Matcher::compound(const Compound& c, int node)
{
    for (const Simple& s : c.simples)
        if (!simple(s, node))
            return false;
    return true;
}

// Right to left. The failure says how far back a caller has to go, which keeps
// long descendant and sibling chains from being tried in every combination.
Matcher::R Matcher::match_from(const Selector& s, size_t i, int node)
{
    if (!compound(s.compounds[i], node))
        return R::No;
    if (i == 0)
        return R::Yes;
    const char combinator = s.combinators[i - 1];
    switch (combinator)
    {
    case '+':
    case '~':
        for (int p = prev_element(node); p >= 0; p = prev_element(p))
        {
            const R r = match_from(s, i - 1, p);
            if (combinator == '+' || r == R::Yes || r == R::Never || r == R::NoSiblings)
                return r;
        }
        return R::NoSiblings;
    default:
        for (int p = parent_element(node); p >= 0; p = parent_element(p))
        {
            const R r = match_from(s, i - 1, p);
            if (r == R::Yes || r == R::Never)
                return r;
            if (combinator == '>')
                return R::NoSiblings;
        }
        return R::Never;
    }
}

bool Matcher::matches(const Selector& s, int node)
{
    return !s.compounds.empty() && match_from(s, s.compounds.size() - 1, node) == R::Yes;
}

} // namespace css
} // namespace doc
} // namespace dil
