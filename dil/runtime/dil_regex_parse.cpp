// The regular-expression parser: JavaScript's syntax into dil::re::Program.
//
// dilc compiles this file in, to check and compile the patterns a .dil writes
// literally; a device links it only through RegExp() built while running, in
// an app built with the REGEX keyword. See dil_regex.h.
//
// What it takes: characters and escapes (\n \r \t \v \f \0 \xHH \uHHHH \u{H...}
// \cX and any escaped punctuation), '.', classes with ranges and negation,
// \d \D \w \W \s \S (inside classes too), ^ $ \b \B, groups, (?:...), named
// groups (?<name>...) and \k<name>, lookahead (?=...) (?!...) and lookbehind
// (?<=...) (?<!...), alternation, * + ? {n} {n,} {n,m} and their lazy forms,
// back references \1..\99, and \p{...} \P{...} where the property tables are
// linked (see dil_regex.h).

#include "dil/runtime/dil_regex.h"
#include "dil/runtime/dil_unicode.h"

#include <algorithm>
#include <mutex>

namespace dil {
namespace re {

PropertyFn g_property = nullptr;

namespace {

// Every code point canon() changes, in order, with the u flag ([1]) and
// without ([0]): worked out once, on the first class made under i. Namespace
// scope with a once_flag rather than a function-local static: DIL is built
// with -fno-threadsafe-statics, and RegExp() is made on any thread. No code
// point past Adlam has a case.
std::vector<uint32_t> g_cased[2];
std::once_flag        g_cased_once[2];

const std::vector<uint32_t>& cased(bool unicode)
{
    const int u = unicode ? 1 : 0;
    std::call_once(g_cased_once[u], [u] {
        std::vector<uint32_t>& v = g_cased[u];
        for (uint32_t m = 0; m <= 0x1E95F; ++m)
            if (canon(m, u != 0) != m)
                v.push_back(m);
    });
    return g_cased[u];
}

struct Node
{
    enum Kind
    {
        Empty, Char, Any, Class, Cat, Alt, Repeat, Group, Bol, Eol, WordB, BackRef, Look
    };
    Kind              kind  = Empty;
    uint32_t          c     = 0;       // Char
    int               index = -1;      // Class: class index; Group: capture group or -1; BackRef
    bool              neg   = false;   // Class, WordB, Look
    bool              behind = false;  // Look: a lookbehind
    int               min = 0, max = 0;   // Repeat; max -1 is unbounded
    bool              greedy = true;
    std::string       name;            // BackRef by \k<name>, until it is resolved
    std::vector<Node> kids;
};

constexpr int kMaxCode = 30000;   // instructions: a pattern bigger than this is refused

class Parser
{
public:
    Parser(const std::u32string& p, Program& prog) : p_(p), prog_(prog) {}

    bool parse(Node& out, std::string& err)
    {
        // `\k` is a named back reference only in a pattern that names a group,
        // as JavaScript reads it without the u flag; in one that names none it
        // is refused rather than read as a 'k'.
        for (size_t j = 0; j + 3 < p_.size(); ++j)
            if (p_[j] == '\\')
                ++j;
            else if (p_[j] == '(' && p_[j + 1] == '?' && p_[j + 2] == '<' && p_[j + 3] != '=' &&
                     p_[j + 3] != '!')
                named_ = true;

        if (!alt(out, 0))
        {
            err = err_;
            return false;
        }
        if (i_ < p_.size())
        {
            err = p_[i_] == ')' ? "an unmatched ')'" : "unexpected '" + utf8(p_[i_]) + "'";
            return false;
        }
        for (int b : backrefs_)
            if (b >= groups_)
            {
                err = "\\" + std::to_string(b) + " names a group the pattern does not have";
                return false;
            }
        for (const std::string& n : name_refs_)
        {
            bool found = false;
            for (const std::string& have : names_)
                found = found || have == n;
            if (!found)
            {
                err = "\\k<" + n + "> names a group the pattern does not have";
                return false;
            }
        }
        prog_.groups = groups_;
        if (named_)
        {
            names_.resize((size_t)groups_);
            prog_.names = names_;
        }
        return true;
    }

private:
    const std::u32string&    p_;
    Program&                 prog_;
    size_t                   i_      = 0;
    int                      groups_ = 1;
    std::vector<int>         backrefs_;
    std::vector<std::string> names_;       // per group, as they are opened
    std::vector<std::string> name_refs_;   // what each \k<name> names
    bool                     named_  = false;
    std::string              err_;

    // A group's name after `(?<` or `\k<`, up to the `>`: JavaScript's
    // identifiers -- a letter, `$` or `_`, then those and digits; any
    // character past ASCII is taken as a letter.
    bool group_name(std::string& out)
    {
        out.clear();
        const size_t start = i_;
        while (i_ < p_.size() && p_[i_] != '>')
        {
            const char32_t c  = p_[i_];
            const bool     ok = c >= 0x80 || c == '$' || c == '_' || (c >= 'a' && c <= 'z') ||
                            (c >= 'A' && c <= 'Z') || (i_ > start && c >= '0' && c <= '9');
            if (!ok)
                return fail("a group's name is a letter, '$' or '_', then those and digits");
            uni::encode((uint32_t)c, out);
            ++i_;
        }
        if (!at('>') || out.empty())
            return fail("a group's name ends with '>'");
        ++i_;
        return true;
    }

    // \p{name}, \p{name=value} and \P{...}, the cursor on the 'p': its ranges,
    // complemented for \P.
    bool property(std::vector<Range>& r)
    {
        const bool neg = p_[i_] == 'P';
        ++i_;
        if (!at('{'))
            return fail("\\p takes a property in braces: \\p{L}, \\p{Script=Greek}");
        ++i_;
        std::string name, value;
        std::string* into = &name;
        while (i_ < p_.size() && p_[i_] != '}')
        {
            const char32_t c = p_[i_++];
            if (c == '=' && into == &name)
            {
                into = &value;
                continue;
            }
            if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_'))
                return fail("\\p{...} holds a property's name, and '=' and a value");
            into->push_back((char)c);
        }
        if (!at('}') || name.empty() || (into == &value && value.empty()))
            return fail("\\p{...} holds a property's name, and '=' and a value");
        ++i_;
        if (!g_property)
            return fail("\\p{...} in a pattern made while running needs Unicode's property "
                        "tables: build the app with REGEX_UNICODE in place of REGEX");
        std::vector<Range> got;
        std::string        why;
        if (!g_property(name, value, got, why))
            return fail(why);
        if (neg)
            got = complement(got);
        r.insert(r.end(), got.begin(), got.end());
        return true;
    }

    static std::string utf8(uint32_t c)
    {
        std::string s;
        uni::encode(c, s);
        return s;
    }

    bool fail(const std::string& why)
    {
        if (err_.empty())
            err_ = why;
        return false;
    }

    bool at(char32_t c) const { return i_ < p_.size() && p_[i_] == c; }

    bool alt(Node& out, int depth)
    {
        if (depth > 200)
            return fail("the pattern nests too deeply");
        Node first;
        if (!concat(first, depth))
            return false;
        if (!at('|'))
        {
            out = std::move(first);
            return true;
        }
        out.kind = Node::Alt;
        out.kids.push_back(std::move(first));
        while (at('|'))
        {
            ++i_;
            Node next;
            if (!concat(next, depth))
                return false;
            out.kids.push_back(std::move(next));
        }
        return true;
    }

    bool concat(Node& out, int depth)
    {
        out.kind = Node::Cat;
        while (i_ < p_.size() && p_[i_] != '|' && p_[i_] != ')')
        {
            Node piece;
            if (!quantified(piece, depth))
                return false;
            if (piece.kind != Node::Empty)
                out.kids.push_back(std::move(piece));
        }
        return true;
    }

    // {n}, {n,}, {n,m}: false (and i_ untouched) when what follows '{' is not
    // one, in which case the brace is a character, as JavaScript reads it.
    bool braces(int& lo, int& hi)
    {
        size_t j = i_ + 1;
        auto   number = [&](int& v) {
            const size_t s = j;
            long         n = 0;
            while (j < p_.size() && p_[j] >= '0' && p_[j] <= '9')
            {
                n = n * 10 + (long)(p_[j] - '0');
                if (n > 100000)
                    n = 100000;
                ++j;
            }
            v = (int)n;
            return j > s;
        };
        if (!number(lo))
            return false;
        hi = lo;
        if (j < p_.size() && p_[j] == ',')
        {
            ++j;
            if (!number(hi))
                hi = -1;
        }
        if (j >= p_.size() || p_[j] != '}')
            return false;
        i_ = j + 1;
        return true;
    }

    bool quantified(Node& out, int depth)
    {
        const size_t atom_at = i_;
        Node         a;
        if (!atom(a, depth))
            return false;

        int lo = -1, hi = -1;
        if (at('*'))      { lo = 0; hi = -1; ++i_; }
        else if (at('+')) { lo = 1; hi = -1; ++i_; }
        else if (at('?')) { lo = 0; hi = 1; ++i_; }
        else if (at('{') && braces(lo, hi))
        {
            if (hi >= 0 && hi < lo)
                return fail("{" + std::to_string(lo) + "," + std::to_string(hi) +
                            "}: the numbers are out of order");
        }
        else
        {
            out = std::move(a);
            return true;
        }

        if (a.kind == Node::Bol || a.kind == Node::Eol || a.kind == Node::WordB ||
            a.kind == Node::Look || i_ - 1 == atom_at)
            return fail("nothing to repeat");

        Node r;
        r.kind = Node::Repeat;
        r.min  = lo;
        r.max  = hi;
        if (at('?'))
        {
            r.greedy = false;
            ++i_;
        }
        r.kids.push_back(std::move(a));
        out = std::move(r);
        return true;
    }

    // Sorted and merged whatever made it: in_ranges() searches a class by
    // halves (review 2026-11-21b A1).
    int add_class(std::vector<Range> ranges)
    {
        normalize(ranges);
        if (prog_.flags & IgnoreCase)
            close_over_canon(ranges, (prog_.flags & Unicode) != 0);
        prog_.classes.push_back(std::move(ranges));
        return (int)prog_.classes.size() - 1;
    }

    // Under i, a class takes in the canonical form of every member, so that a
    // character matches when it or its canon() is in the class: JavaScript's
    // "some member canonicalises as the character does" (in_ranges()). Only
    // code points that have a case can change, and none lies past Adlam.
    //
    // Only the code points canon() moves are looked at (cased(), a few
    // thousand), not every one in the range: a complemented class under i was
    // 125 000 canon() calls each time it was made (review 2026-11-21b A2). A
    // canonical form already inside its own range is not added again.
    static void close_over_canon(std::vector<Range>& r, bool unicode)
    {
        const std::vector<uint32_t>& moved = cased(unicode);
        const size_t                 n     = r.size();
        for (size_t i = 0; i < n; ++i)
        {
            const uint32_t lo = r[i].lo, hi = r[i].hi;   // copied: push_back moves r
            for (auto it = std::lower_bound(moved.begin(), moved.end(), lo); it != moved.end() && *it <= hi; ++it)
            {
                const uint32_t k = canon(*it, unicode);
                if (k < lo || k > hi)
                    r.push_back({ k, k });
            }
        }
        if (r.size() != n)
            normalize(r);
    }

    static void digit_ranges(std::vector<Range>& r) { r.push_back({ '0', '9' }); }
    static void word_ranges(std::vector<Range>& r)
    {
        r.push_back({ '0', '9' });
        r.push_back({ 'A', 'Z' });
        r.push_back({ '_', '_' });
        r.push_back({ 'a', 'z' });
    }
    static void space_ranges(std::vector<Range>& r)
    {
        r.push_back({ 0x09, 0x0D });
        r.push_back({ 0x20, 0x20 });
        r.push_back({ 0xA0, 0xA0 });
        r.push_back({ 0x1680, 0x1680 });
        r.push_back({ 0x2000, 0x200A });
        r.push_back({ 0x2028, 0x2029 });
        r.push_back({ 0x202F, 0x202F });
        r.push_back({ 0x205F, 0x205F });
        r.push_back({ 0x3000, 0x3000 });
        r.push_back({ 0xFEFF, 0xFEFF });
    }

    // Everything not in `r`, which is sorted and does not overlap.
    static std::vector<Range> complement(std::vector<Range> r)
    {
        normalize(r);
        std::vector<Range> out;
        uint32_t           next = 0;
        for (const Range& x : r)
        {
            if (x.lo > next)
                out.push_back({ next, x.lo - 1 });
            next = x.hi + 1;
        }
        if (next <= 0x10FFFF)
            out.push_back({ next, 0x10FFFF });
        return out;
    }

    static void normalize(std::vector<Range>& r)
    {
        // Sorted on where each starts (which of two that start together comes
        // first does not matter: the merge keeps the further end). It was an
        // insertion sort, quadratic in what a class under `i` grows to -- \S,
        // \W or a negated class closed over case is some 3,000 ranges, out of
        // order, at every RegExp made at run time.
        std::sort(r.begin(), r.end(), [](const Range& a, const Range& b) { return a.lo < b.lo; });
        std::vector<Range> out;
        for (const Range& x : r)
        {
            if (!out.empty() && x.lo <= out.back().hi + 1)
            {
                if (x.hi > out.back().hi)
                    out.back().hi = x.hi;
            }
            else
                out.push_back(x);
        }
        r = out;
    }

    static int hex(char32_t c)
    {
        if (c >= '0' && c <= '9') return (int)(c - '0');
        if (c >= 'a' && c <= 'f') return (int)(c - 'a' + 10);
        if (c >= 'A' && c <= 'F') return (int)(c - 'A' + 10);
        return -1;
    }

    // An escape's character, after the backslash: false if it is none.
    bool escaped_char(uint32_t& out)
    {
        if (i_ >= p_.size())
            return fail("a pattern cannot end with '\\'");
        const char32_t c = p_[i_++];
        switch (c)
        {
        case 'n': out = '\n'; return true;
        case 'r': out = '\r'; return true;
        case 't': out = '\t'; return true;
        case 'v': out = 0x0B; return true;
        case 'f': out = 0x0C; return true;
        case '0':
            if (i_ < p_.size() && p_[i_] >= '0' && p_[i_] <= '9')
                return fail("octal escapes are not supported");
            out = 0;
            return true;
        case 'c':
            if (i_ < p_.size() && ((p_[i_] >= 'a' && p_[i_] <= 'z') || (p_[i_] >= 'A' && p_[i_] <= 'Z')))
            {
                out = (uint32_t)(p_[i_++] % 32);
                return true;
            }
            return fail("\\c takes a letter");
        case 'x':
        {
            if (i_ + 1 < p_.size() && hex(p_[i_]) >= 0 && hex(p_[i_ + 1]) >= 0)
            {
                out = (uint32_t)(hex(p_[i_]) * 16 + hex(p_[i_ + 1]));
                i_ += 2;
                return true;
            }
            return fail("\\x takes two hexadecimal digits");
        }
        case 'u':
        {
            if (at('{'))
            {
                ++i_;
                uint32_t v = 0;
                int      n = 0;
                while (i_ < p_.size() && hex(p_[i_]) >= 0)
                {
                    v = v * 16 + (uint32_t)hex(p_[i_++]);
                    if (v > 0x10FFFF)
                        return fail("\\u{...} is past U+10FFFF");
                    ++n;
                }
                if (!n || !at('}'))
                    return fail("\\u{...} takes hexadecimal digits and a '}'");
                ++i_;
                out = v;
                return true;
            }
            if (i_ + 3 < p_.size() && hex(p_[i_]) >= 0 && hex(p_[i_ + 1]) >= 0 &&
                hex(p_[i_ + 2]) >= 0 && hex(p_[i_ + 3]) >= 0)
            {
                out = (uint32_t)(hex(p_[i_]) << 12 | hex(p_[i_ + 1]) << 8 |
                                 hex(p_[i_ + 2]) << 4 | hex(p_[i_ + 3]));
                i_ += 4;
                return true;
            }
            return fail("\\u takes four hexadecimal digits, or {...}");
        }
        default:
            break;
        }
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '1' && c <= '9'))
        {
            --i_;
            return false;   // a class escape or a back reference: not a character
        }
        out = c;   // \/ \. \\ \( and any other punctuation, or a character as it is
        return true;
    }

    // \d \D \w \W \s \S: its ranges, and whether it was one.
    bool class_escape(char32_t c, std::vector<Range>& r)
    {
        std::vector<Range> base;
        switch (c)
        {
        case 'd': case 'D': digit_ranges(base); break;
        case 'w': case 'W':
            word_ranges(base);
            // With i and u, JavaScript's word characters are those whose fold
            // is one: U+017F (s) and U+212A (k) too, and \W leaves them out.
            if ((prog_.flags & IgnoreCase) && (prog_.flags & Unicode))
            {
                base.push_back({ 0x017F, 0x017F });
                base.push_back({ 0x212A, 0x212A });
            }
            break;
        case 's': case 'S': space_ranges(base); break;
        default: return false;
        }
        if (c == 'D' || c == 'W' || c == 'S')
            base = complement(base);
        r.insert(r.end(), base.begin(), base.end());
        return true;
    }

    bool set(Node& out)
    {
        ++i_;   // '['
        bool neg = false;
        if (at('^'))
        {
            neg = true;
            ++i_;
        }
        std::vector<Range> r;
        while (i_ < p_.size() && p_[i_] != ']')
        {
            uint32_t lo  = 0;
            bool     one = false;   // a single character, so a range may follow
            if (p_[i_] == '\\')
            {
                ++i_;
                if (i_ < p_.size() && class_escape(p_[i_], r))
                {
                    ++i_;
                    continue;
                }
                if (i_ < p_.size() && (p_[i_] == 'p' || p_[i_] == 'P'))
                {
                    if (!property(r))
                        return false;
                    continue;
                }
                if (i_ < p_.size() && p_[i_] == 'b')
                {
                    ++i_;
                    lo  = 0x08;   // [\b] is a backspace
                    one = true;
                }
                else if (i_ < p_.size() && p_[i_] == '-')
                {
                    ++i_;
                    lo  = '-';
                    one = true;
                }
                else
                {
                    if (!escaped_char(lo))
                        return fail(err_.empty() ? "\\" + utf8(p_[i_]) + " is not an escape a class takes" : err_);
                    one = true;
                }
            }
            else
            {
                lo  = p_[i_++];
                one = true;
            }
            if (one && at('-') && i_ + 1 < p_.size() && p_[i_ + 1] != ']')
            {
                ++i_;   // '-'
                uint32_t hi = 0;
                if (p_[i_] == '\\')
                {
                    ++i_;
                    std::vector<Range> probe;
                    if (i_ < p_.size() && (class_escape(p_[i_], probe) || p_[i_] == 'p' || p_[i_] == 'P'))
                        return fail("a range cannot end in a class such as \\d");
                    if (!escaped_char(hi))
                        return fail(err_.empty() ? "a bad escape in a range" : err_);
                }
                else
                    hi = p_[i_++];
                if (hi < lo)
                    return fail("[" + utf8(lo) + "-" + utf8(hi) + "]: the range is out of order");
                r.push_back({ lo, hi });
            }
            else
                r.push_back({ lo, lo });
        }
        if (!at(']'))
            return fail("an unterminated character class");
        ++i_;
        normalize(r);
        out.kind  = Node::Class;
        out.neg   = neg;
        out.index = add_class(std::move(r));
        return true;
    }

    bool atom(Node& out, int depth)
    {
        const char32_t c = p_[i_];
        switch (c)
        {
        case '(':
        {
            ++i_;
            Node group;
            group.kind = Node::Group;
            if (at('?'))
            {
                ++i_;
                if (at(':'))
                    ++i_;
                else if (at('=') || at('!'))
                {
                    group.kind = Node::Look;
                    group.neg  = p_[i_] == '!';
                    ++i_;
                }
                else if (at('<') && i_ + 1 < p_.size() && (p_[i_ + 1] == '=' || p_[i_ + 1] == '!'))
                {
                    group.kind   = Node::Look;
                    group.behind = true;
                    group.neg    = p_[i_ + 1] == '!';
                    i_ += 2;
                }
                else if (at('<'))
                {
                    ++i_;
                    std::string name;
                    if (!group_name(name))
                        return false;
                    for (const std::string& have : names_)
                        if (have == name)
                            return fail("the group name '" + name + "' is given twice");
                    group.index = groups_++;
                    names_.resize((size_t)groups_);
                    names_[(size_t)group.index] = name;
                }
                else
                    return fail("(? must be followed by :, =, !, <=, <! or <name>");
            }
            else
                group.index = groups_++;
            Node inner;
            if (!alt(inner, depth + 1))
                return false;
            if (!at(')'))
                return fail("an unterminated group");
            ++i_;
            group.kids.push_back(std::move(inner));
            out = std::move(group);
            return true;
        }
        case '[':
            return set(out);
        case '.':
            ++i_;
            out.kind = Node::Any;
            return true;
        case '^':
            ++i_;
            out.kind = Node::Bol;
            return true;
        case '$':
            ++i_;
            out.kind = Node::Eol;
            return true;
        case '*': case '+': case '?':
            return fail("nothing to repeat");
        case '{':
        {
            int lo, hi;
            const size_t save = i_;
            if (braces(lo, hi))
            {
                i_ = save;
                return fail("nothing to repeat");
            }
            ++i_;
            out.kind = Node::Char;
            out.c    = '{';
            return true;
        }
        case '\\':
        {
            ++i_;
            if (i_ >= p_.size())
                return fail("a pattern cannot end with '\\'");
            const char32_t e = p_[i_];
            if (e == 'b' || e == 'B')
            {
                ++i_;
                out.kind = Node::WordB;
                out.neg  = e == 'B';
                return true;
            }
            std::vector<Range> r;
            if (class_escape(e, r))
            {
                ++i_;
                out.kind  = Node::Class;
                out.index = add_class(std::move(r));
                return true;
            }
            if (e >= '1' && e <= '9')
            {
                int n = 0;
                while (i_ < p_.size() && p_[i_] >= '0' && p_[i_] <= '9' && n < 10)
                    n = n * 10 + (int)(p_[i_++] - '0');
                out.kind  = Node::BackRef;
                out.index = n;
                backrefs_.push_back(n);
                return true;
            }
            if (e == 'k')
            {
                if (!named_)
                    return fail("\\k<name> names a group, and this pattern names none");
                ++i_;
                if (!at('<'))
                    return fail("\\k takes a group's name: \\k<name>");
                ++i_;
                std::string name;
                if (!group_name(name))
                    return false;
                out.kind = Node::BackRef;
                out.name = name;
                name_refs_.push_back(name);
                return true;
            }
            if (e == 'p' || e == 'P')
            {
                std::vector<Range> pr;
                if (!property(pr))
                    return false;
                normalize(pr);
                out.kind  = Node::Class;
                out.index = add_class(std::move(pr));
                return true;
            }
            uint32_t ch = 0;
            if (!escaped_char(ch))
                return fail(err_.empty() ? "\\" + utf8(e) + " is not a known escape" : err_);
            out.kind = Node::Char;
            out.c    = ch;
            return true;
        }
        default:
            ++i_;
            out.kind = Node::Char;
            out.c    = c;
            return true;
        }
    }
};

bool nullable(const Node& n)
{
    switch (n.kind)
    {
    case Node::Char: case Node::Any: case Node::Class:
        return false;
    case Node::Cat:
        for (const Node& k : n.kids)
            if (!nullable(k))
                return false;
        return true;
    case Node::Alt:
        for (const Node& k : n.kids)
            if (nullable(k))
                return true;
        return false;
    case Node::Repeat:
        return n.min == 0 || nullable(n.kids[0]);
    case Node::Group:
        return nullable(n.kids[0]);
    default:
        return true;
    }
}

class Emitter
{
public:
    Emitter(Program& p, bool icase) : p_(p), icase_(icase) {}

    bool emit(const Node& n)
    {
        if ((int)p_.code.size() > kMaxCode)
            return false;
        switch (n.kind)
        {
        case Node::Empty:
            return true;
        case Node::Char:
            put(back_ ? Op::CharB : Op::Char, false, (int32_t)(icase_ ? canon(n.c, (p_.flags & Unicode) != 0) : n.c));
            return true;
        case Node::Any:
            put(back_ ? Op::AnyB : Op::Any);
            return true;
        case Node::Class:
            put(back_ ? Op::ClassB : Op::Class, n.neg, n.index);
            return true;
        case Node::Bol:
            put(Op::Bol);
            return true;
        case Node::Eol:
            put(Op::Eol);
            return true;
        case Node::WordB:
            put(Op::WordB, n.neg);
            return true;
        case Node::BackRef:
        {
            int g = n.index;
            for (size_t k = 0; g < 0 && k < p_.names.size(); ++k)
                if (p_.names[k] == n.name)
                    g = (int)k;
            put(back_ ? Op::BackRefB : Op::BackRef, false, g);
            return true;
        }
        // Matched backwards, a sequence is matched from its last piece.
        case Node::Cat:
            if (back_)
            {
                for (size_t k = n.kids.size(); k-- > 0;)
                    if (!emit(n.kids[k]))
                        return false;
                return true;
            }
            for (const Node& k : n.kids)
                if (!emit(k))
                    return false;
            return true;
        // ...and a group's end is reached before its start.
        case Node::Group:
            if (n.index >= 0)
                put(Op::Save, false, 2 * n.index + (back_ ? 1 : 0));
            if (!emit(n.kids[0]))
                return false;
            if (n.index >= 0)
                put(Op::Save, false, 2 * n.index + (back_ ? 0 : 1));
            return true;
        // A lookahead's body runs forwards and a lookbehind's backwards, from
        // the position, whichever way the pattern around it runs.
        case Node::Look:
        {
            const int  look  = put(Op::Look, n.neg);
            const bool outer = back_;
            back_            = n.behind;
            const bool ok    = emit(n.kids[0]);
            back_            = outer;
            if (!ok)
                return false;
            put(Op::LookEnd);
            p_.code[(size_t)look].a = here();
            return true;
        }
        case Node::Alt:
        {
            std::vector<int> jumps;
            for (size_t i = 0; i < n.kids.size(); ++i)
            {
                int split = -1;
                if (i + 1 < n.kids.size())
                    split = put(Op::Split);
                if (split >= 0)
                    p_.code[(size_t)split].a = here();
                if (!emit(n.kids[i]))
                    return false;
                if (i + 1 < n.kids.size())
                {
                    jumps.push_back(put(Op::Jmp));
                    p_.code[(size_t)split].b = here();
                }
            }
            for (int j : jumps)
                p_.code[(size_t)j].a = here();
            return true;
        }
        case Node::Repeat:
            return repeat(n);
        }
        return true;
    }

private:
    Program& p_;
    bool     icase_;
    bool     back_ = false;   // inside a lookbehind: matching right to left

    int here() const { return (int)p_.code.size(); }

    int put(Op op, bool neg = false, int32_t a = 0, int32_t b = 0)
    {
        Inst i;
        i.op  = op;
        i.neg = neg;
        i.a   = a;
        i.b   = b;
        p_.code.push_back(i);
        return here() - 1;
    }

    // A Split whose preferred branch is the next instruction when greedy.
    void branch(int split, int body, int out, bool greedy)
    {
        p_.code[(size_t)split].a = greedy ? body : out;
        p_.code[(size_t)split].b = greedy ? out : body;
    }

    // The capture groups inside `n`: [lo, hi), empty when lo >= hi. Groups are
    // numbered as their '(' comes, so those inside one atom run together.
    static void groups_in(const Node& n, int& lo, int& hi)
    {
        if (n.kind == Node::Group && n.index >= 0)
        {
            lo = lo < 0 || n.index < lo ? n.index : lo;
            hi = n.index + 1 > hi ? n.index + 1 : hi;
        }
        for (const Node& k : n.kids)
            groups_in(k, lo, hi);
    }

    bool repeat(const Node& n)
    {
        const Node& kid = n.kids[0];
        // Each pass starts with the kid's groups unset (ECMAScript's
        // RepeatMatcher): what an earlier pass captured does not show
        // through a pass that took another way.
        int glo = -1, ghi = -1;
        groups_in(kid, glo, ghi);
        auto reset = [&] {
            if (glo >= 0 && glo < ghi)
                put(Op::Reset, false, 2 * glo, 2 * ghi);
        };
        auto pass = [&] {
            reset();
            return emit(kid);
        };
        for (int k = 0; k < n.min; ++k)
            if (!pass())
                return false;
        if (n.max < 0)
        {
            // L: split(body, out); [mark r]; body; [progress r]; jmp L; out:
            const bool guard = nullable(kid);
            const int  reg   = guard ? p_.regs++ : -1;
            const int  loop  = put(Op::Split);
            const int  body  = here();
            if (guard)
                put(Op::Mark, false, reg);
            if (!pass())
                return false;
            if (guard)
                put(Op::Progress, false, reg);
            put(Op::Jmp, false, loop);
            branch(loop, body, here(), n.greedy);
            return true;
        }
        // Up to max - min more, each optional: split(body, out) [mark r] body
        // [progress r] ... An optional pass that matched nothing fails, as
        // the starred loop's does (ECMAScript's RepeatMatcher: once min is
        // met, an empty iteration is a failure), so the kid's other ways get
        // their turn: /(?:|b){1,2}/ on "b" is "b", not "".
        const bool       guard = nullable(kid);
        const int        reg   = guard && n.max > n.min ? p_.regs++ : -1;
        std::vector<int> splits;
        for (int k = n.min; k < n.max; ++k)
        {
            splits.push_back(put(Op::Split));
            if (guard)
                put(Op::Mark, false, reg);
            if (!pass())
                return false;
            if (guard)
                put(Op::Progress, false, reg);
            if ((int)p_.code.size() > kMaxCode)
                return false;
        }
        const int out = here();
        for (int s : splits)
            branch(s, s + 1, out, n.greedy);
        return true;
    }
};

} // namespace

bool parse_flags(const std::string& flags, uint8_t& out, std::string& error)
{
    out = 0;
    for (char f : flags)
    {
        uint8_t bit = 0;
        switch (f)
        {
        case 'g': bit = Global; break;
        case 'i': bit = IgnoreCase; break;
        case 'm': bit = Multiline; break;
        case 's': bit = DotAll; break;
        case 'u': bit = Unicode; break;
        case 'y': bit = Sticky; break;
        default:
            error = std::string("'") + f + "' is not a flag; a regexp takes g, i, m, s, u and y";
            return false;
        }
        if (out & bit)
        {
            error = std::string("the flag '") + f + "' is given twice";
            return false;
        }
        out |= bit;
    }
    return true;
}

bool parse(const std::string& pattern, const std::string& flags, Program& out,
           std::string& error)
{
    out = Program();
    if (!parse_flags(flags, out.flags, error))
        return false;

    std::u32string p;
    for (size_t i = 0; i < pattern.size();)
        p.push_back((char32_t)uni::decode(pattern, i));

    Node   root;
    Parser parser(p, out);
    if (!parser.parse(root, error))
        return false;

    Emitter e(out, (out.flags & IgnoreCase) != 0);
    Inst    save0;
    save0.op = Op::Save;
    save0.a  = 0;
    out.code.push_back(save0);
    if (!e.emit(root))
    {
        error = "the pattern is too large once its repetitions are written out";
        return false;
    }
    Inst save1;
    save1.op = Op::Save;
    save1.a  = 1;
    out.code.push_back(save1);
    Inst match;
    match.op = Op::Match;
    out.code.push_back(match);
    return true;
}

} // namespace re
} // namespace dil
